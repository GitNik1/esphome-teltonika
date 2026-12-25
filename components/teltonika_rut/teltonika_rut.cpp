#include "teltonika_rut.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace esphome {
namespace teltonika_rut {

static const char *const TAG = "teltonika_rut";

// Wie lange auf eine Antwort gewartet wird, bestimmt der Modbus-Hub (send_wait_time)
static const uint8_t MAX_ATTEMPTS = 2;  // 1 Versuch + 1 Retry
static const uint8_t FAILURES_FOR_OFFLINE = 3;

// Teltonika liefert 32-Bit-Werte big-endian: hohes Wort zuerst (ABCD)
static uint16_t get_u16(std::span<const uint8_t> d, size_t reg) {
  return (uint16_t(d[reg * 2]) << 8) | uint16_t(d[reg * 2 + 1]);
}
static uint32_t get_u32(std::span<const uint8_t> d, size_t reg) {
  return (uint32_t(get_u16(d, reg)) << 16) | uint32_t(get_u16(d, reg + 1));
}
static float get_f32(std::span<const uint8_t> d, size_t reg) {
  uint32_t raw = get_u32(d, reg);
  float f;
  std::memcpy(&f, &raw, sizeof(f));
  return f;
}
static std::string get_str(std::span<const uint8_t> d, size_t reg, size_t count) {
  std::string s;
  for (size_t i = reg * 2; i < (reg + count) * 2 && i < d.size(); i++) {
    if (d[i] == 0)
      break;
    s += char(d[i]);
  }
  return s;
}
static void publish_u32(sensor::Sensor *s, std::span<const uint8_t> d, size_t reg) {
  if (s != nullptr)
    s->publish_state((float) get_u32(d, reg));
}

// GPS-Geschwindigkeit ist je nach RutOS-Firmware float oder u32 (km/h). Ein Versions-
// Register gibt es nicht, daher wertbasierte Erkennung: kleine Ganzzahlen ergeben als
// float interpretiert Denormals nahe 0, echte floats liegen im plausiblen Bereich.
static float parse_gps_speed(std::span<const uint8_t> d, size_t reg) {
  const uint32_t u = get_u32(d, reg);
  if (u == 0)
    return 0.0f;
  const float f = get_f32(d, reg);
  if (std::isfinite(f) && f >= 0.01f && f < 1000.0f)
    return f;
  if (u < 1000)
    return (float) u;
  return NAN;
}

void TeltonikaRUT::update() {
  if (!this->queue_.empty()) {
    ESP_LOGW(TAG, "Vorheriger Abfragezyklus noch nicht fertig (%u Anfragen offen), Zyklus uebersprungen",
             (unsigned) this->queue_.size());
    return;
  }

  const uint32_t now = millis();
  bool slow_due =
      !this->slow_polled_once_ || (now - this->last_slow_poll_) >= this->slow_update_interval_;
  if (slow_due) {
    this->last_slow_poll_ = now;
    this->slow_polled_once_ = true;
  }

  // Schnelle Bloecke: jeden Zyklus
  if (this->uptime_sensor_ != nullptr || this->signal_strength_sensor_ != nullptr ||
      this->temperature_sensor_ != nullptr)
    this->enqueue_read_(Block::SYSTEM, 1, 6);
  if (this->digital_input_binary_sensor_ != nullptr || this->isolated_input_binary_sensor_ != nullptr ||
      this->wan_ip_text_sensor_ != nullptr || this->analog_input_sensor_ != nullptr)
    this->enqueue_read_(Block::INPUTS, 135, 8);
  if (this->gps_latitude_sensor_ != nullptr || this->gps_longitude_sensor_ != nullptr ||
      this->gps_position_text_sensor_ != nullptr)
    this->enqueue_read_(Block::GPS_POS, 143, 4);
  if (this->gps_speed_sensor_ != nullptr || this->gps_satellites_sensor_ != nullptr ||
      this->gps_accuracy_sensor_ != nullptr)
    this->enqueue_read_(Block::GPS_INFO, 179, 6);
  if (this->has_state_switch_(201) || this->has_state_switch_(202))
    this->enqueue_read_(Block::OUTPUTS, 201, 2);
  if (this->active_sim_sensor_ != nullptr || this->sim_select_ != nullptr)
    this->enqueue_read_(Block::SIM, REG_SIM_SELECT, 1);
  if (this->router_time_sensor_ != nullptr)
    this->enqueue_read_(Block::TIME, 364, 2);

  // Langsame Bloecke: nur alle slow_update_interval (Netzinfos/Zaehler aendern sich selten)
  if (slow_due) {
    if (this->network_operator_text_sensor_ != nullptr)
      this->enqueue_read_(Block::NETWORK_OPERATOR, 23, 16);
    if (this->network_type_text_sensor_ != nullptr)
      this->enqueue_read_(Block::NETWORK_TYPE, 119, 16);
    if (this->network_registration_text_sensor_ != nullptr)
      this->enqueue_read_(Block::NETWORK_REG, 103, 16);
    if (this->imsi_text_sensor_ != nullptr)
      this->enqueue_read_(Block::IMSI, 348, 16);
    if (this->data_rx_today_sensor_ != nullptr || this->data_tx_today_sensor_ != nullptr ||
        this->data_rx_week_sensor_ != nullptr || this->data_tx_week_sensor_ != nullptr ||
        this->data_rx_month_sensor_ != nullptr || this->data_tx_month_sensor_ != nullptr ||
        this->data_rx_24h_sensor_ != nullptr || this->data_tx_24h_sensor_ != nullptr)
      this->enqueue_read_(Block::DATA_SIM1, 185, 16);
    if (this->data_rx_today_sim2_sensor_ != nullptr || this->data_tx_today_sim2_sensor_ != nullptr ||
        this->data_rx_week_sim2_sensor_ != nullptr || this->data_tx_week_sim2_sensor_ != nullptr ||
        this->data_rx_month_sim2_sensor_ != nullptr || this->data_tx_month_sim2_sensor_ != nullptr ||
        this->data_rx_24h_sim2_sensor_ != nullptr || this->data_tx_24h_sim2_sensor_ != nullptr)
      this->enqueue_read_(Block::DATA_SIM2, 300, 16);
  }

  // Statisch: nur bis zum ersten Erfolg lesen
  if (!this->imei_read_ && this->imei_text_sensor_ != nullptr)
    this->enqueue_read_(Block::IMEI, 328, 8);
}

void TeltonikaRUT::loop() {
  if (!this->busy_ && !this->queue_.empty())
    this->send_next_();
}

void TeltonikaRUT::enqueue_read_(Block block, uint16_t addr, uint16_t count) {
  Request req;
  req.write = false;
  req.block = block;
  req.addr = addr;
  req.count = count;
  this->queue_.push_back(std::move(req));
}

// Schreibzugriffe kommen vor alle wartenden Lesezugriffe, aber hinter die laufende Anfrage und
// hinter bereits wartende Schreibzugriffe: Befehle muessen in ihrer Reihenfolge ankommen.
void TeltonikaRUT::enqueue_write_(Request req) {
  req.write = true;
  auto pos = this->queue_.begin();
  if (this->busy_ && pos != this->queue_.end())
    ++pos;
  while (pos != this->queue_.end() && pos->write)
    ++pos;
  this->queue_.insert(pos, std::move(req));
}

void TeltonikaRUT::queue_write(uint16_t reg, uint16_t value) {
  Request req;
  req.addr = reg;
  req.value = value;
  // Geht nur die Antwort verloren, darf ein Neustart oder "SIM wechseln" nicht doppelt laufen
  req.retry = reg != REG_REBOOT && !(reg == REG_SIM_SELECT && value == 0);
  this->enqueue_write_(std::move(req));
}

void TeltonikaRUT::send_sms(const std::string &phone, const std::string &message) {
  ESP_LOGI(TAG, "Sende SMS an %s (%u Zeichen)", phone.c_str(), (unsigned) message.size());
  // Inhalt: 10 Register Rufnummer + 80 Register Text (ASCII, 2 Zeichen je Register, erstes im High-Byte)
  Request content;
  content.addr = REG_SMS_CONTENT;
  content.payload.assign(90, 0);
  auto put_char = [&content](size_t pos, char c) {
    content.payload[pos / 2] |= uint16_t(uint8_t(c)) << (pos % 2 == 0 ? 8 : 0);
  };
  for (size_t i = 0; i < phone.size() && i < 20; i++)
    put_char(i, phone[i]);
  for (size_t i = 0; i < message.size() && i < 160; i++)
    put_char(20 + i, message[i]);

  // Der Trigger verschickt, was gerade in den Inhaltsregistern steht. Er darf daher nur nach
  // bestaetigtem Inhalt raus und wird nicht wiederholt (sonst ginge die SMS evtl. doppelt raus).
  Request trigger;
  trigger.addr = REG_SMS_TRIGGER;
  trigger.value = 1;
  trigger.retry = false;
  trigger.needs_previous = true;

  this->enqueue_write_(std::move(content));
  this->enqueue_write_(std::move(trigger));
}

void TeltonikaRUT::send_next_() {
  const Request &req = this->queue_.front();
  bool accepted;
  if (!req.write) {
    accepted = this->read_holding_registers(req.addr, req.count);
  } else if (!req.payload.empty()) {
    accepted = this->write_multiple_registers(req.addr, req.payload);
  } else {
    accepted = this->write_single_register(req.addr, req.value);
  }
  if (accepted) {
    this->busy_ = true;
    return;
  }
  // Abgelehnte Anfragen meldet der Hub nicht mehr zurueck
  ESP_LOGW(TAG, "Modbus-Hub hat die Anfrage abgelehnt (Register %u)", req.addr + 1);
  const Request rejected = this->finish_current_();
  if (rejected.write)
    this->write_failed_(rejected);
}

bool TeltonikaRUT::is_current_(std::span<const uint8_t> request_pdu) const {
  // PDU: Funktionscode, Startadresse (big-endian), ...
  if (!this->busy_ || this->queue_.empty() || request_pdu.size() < 3)
    return false;
  const uint16_t addr = (uint16_t(request_pdu[1]) << 8) | uint16_t(request_pdu[2]);
  return addr == this->queue_.front().addr;
}

Request TeltonikaRUT::finish_current_() {
  Request req = std::move(this->queue_.front());
  this->queue_.erase(this->queue_.begin());
  this->busy_ = false;
  this->attempts_ = 0;
  return req;
}

void TeltonikaRUT::on_response(std::span<const uint8_t> request_pdu, std::span<const uint8_t> response_pdu) {
  if (!this->is_current_(request_pdu))
    return;
  const Request req = this->finish_current_();
  this->handle_online_();

  if (req.write) {
    if (req.payload.empty()) {
      this->publish_switch_(req.addr, req.value != 0);
      if (req.addr == REG_SIM_SELECT)
        this->publish_sim_(req.value);
    }
    if (req.addr == REG_SMS_TRIGGER)
      ESP_LOGI(TAG, "SMS vom Router angenommen");
    return;
  }

  // PDU: Funktionscode, Byte-Anzahl, Registerdaten
  if (response_pdu.size() != 2 + size_t(req.count) * 2) {
    ESP_LOGW(TAG, "Unerwartete Antwortlaenge: %u statt %u Bytes (Register %u)", (unsigned) response_pdu.size(),
             (unsigned) (2 + req.count * 2), req.addr + 1);
    return;
  }
  this->parse_read_(req, response_pdu.subspan(2));
}

void TeltonikaRUT::on_error(std::span<const uint8_t> request_pdu, modbus::ExceptionCode exception_code) {
  if (!this->is_current_(request_pdu))
    return;
  const Request req = this->finish_current_();
  // Exception = Geraet hat geantwortet, der Bus funktioniert
  this->handle_online_();
  ESP_LOGW(TAG, "Modbus-Fehler: FC=0x%02X Exception=0x%02X (Register %u)", request_pdu[0],
           static_cast<uint8_t>(exception_code), req.addr + 1);
  if (req.write)
    this->write_failed_(req);
}

bool TeltonikaRUT::on_no_response(std::span<const uint8_t> request_pdu) {
  if (!this->is_current_(request_pdu))
    return false;
  this->attempts_++;
  if (this->queue_.front().retry && this->attempts_ < MAX_ATTEMPTS) {
    ESP_LOGW(TAG, "Keine Antwort vom RUT (Register %u), wiederhole", this->queue_.front().addr + 1);
    return true;  // der Hub sendet dieselbe Anfrage erneut
  }
  const Request req = this->finish_current_();
  ESP_LOGW(TAG, "Keine Antwort vom RUT (Register %u), Anfrage verworfen", req.addr + 1);
  if (req.write)
    this->write_failed_(req);
  this->handle_no_response_();
  return false;
}

void TeltonikaRUT::on_not_sent(std::span<const uint8_t> request_pdu) {
  // Hub-Queue wurde von aussen geleert: Anfrage bleibt vorn und wird aus loop() neu eingereiht
  if (this->is_current_(request_pdu))
    this->busy_ = false;
}

void TeltonikaRUT::write_failed_(const Request &req) {
  if (req.addr == REG_SMS_CONTENT || req.addr == REG_SMS_TRIGGER) {
    ESP_LOGE(TAG, "SMS-Versand fehlgeschlagen");
  } else {
    ESP_LOGE(TAG, "Schreiben von Wert %u in Register %u fehlgeschlagen", req.value, req.addr + 1);
  }
  if (!this->queue_.empty() && this->queue_.front().needs_previous)
    this->queue_.erase(this->queue_.begin());
}

void TeltonikaRUT::handle_online_() {
  this->failed_requests_ = 0;
  this->offline_ = false;
  this->status_clear_warning();
  if (this->connected_binary_sensor_ != nullptr)
    this->connected_binary_sensor_->publish_state(true);
}

void TeltonikaRUT::handle_no_response_() {
  if (this->failed_requests_ < FAILURES_FOR_OFFLINE)
    this->failed_requests_++;
  if (this->failed_requests_ < FAILURES_FOR_OFFLINE)
    return;
  if (!this->offline_) {
    this->offline_ = true;
    this->status_set_warning("RUT antwortet nicht am RS485-Bus");
    this->invalidate_states_();
    if (this->connected_binary_sensor_ != nullptr)
      this->connected_binary_sensor_->publish_state(false);
  }
  // Rest des Zyklus sparen: der naechste update() prueft mit dem ersten Block, ob der Router wieder da
  // ist. Dann auch die langsamen Bloecke sofort lesen, ihre Werte sind jetzt unbekannt.
  this->queue_.erase(
      std::remove_if(this->queue_.begin(), this->queue_.end(), [](const Request &req) { return !req.write; }),
      this->queue_.end());
  this->slow_polled_once_ = false;
}

void TeltonikaRUT::invalidate_states_() {
  sensor::Sensor *const sensors[] = {
      this->uptime_sensor_,
      this->signal_strength_sensor_,
      this->temperature_sensor_,
      this->analog_input_sensor_,
      this->active_sim_sensor_,
      this->gps_latitude_sensor_,
      this->gps_longitude_sensor_,
      this->gps_speed_sensor_,
      this->gps_satellites_sensor_,
      this->gps_accuracy_sensor_,
      this->router_time_sensor_,
      this->data_rx_today_sensor_,
      this->data_tx_today_sensor_,
      this->data_rx_week_sensor_,
      this->data_tx_week_sensor_,
      this->data_rx_month_sensor_,
      this->data_tx_month_sensor_,
      this->data_rx_24h_sensor_,
      this->data_tx_24h_sensor_,
      this->data_rx_today_sim2_sensor_,
      this->data_tx_today_sim2_sensor_,
      this->data_rx_week_sim2_sensor_,
      this->data_tx_week_sim2_sensor_,
      this->data_rx_month_sim2_sensor_,
      this->data_tx_month_sim2_sensor_,
      this->data_rx_24h_sim2_sensor_,
      this->data_tx_24h_sim2_sensor_,
  };
  for (auto *s : sensors) {
    if (s != nullptr)
      s->publish_state(NAN);
  }
  if (this->digital_input_binary_sensor_ != nullptr)
    this->digital_input_binary_sensor_->invalidate_state();
  if (this->isolated_input_binary_sensor_ != nullptr)
    this->isolated_input_binary_sensor_->invalidate_state();
}

bool TeltonikaRUT::has_state_switch_(uint16_t reg) const {
  return std::any_of(this->state_switches_.begin(), this->state_switches_.end(),
                     [reg](const auto &entry) { return entry.first == reg; });
}

void TeltonikaRUT::publish_switch_(uint16_t reg, bool state) {
  for (const auto &entry : this->state_switches_) {
    if (entry.first == reg)
      entry.second->publish_state(state);
  }
}

void TeltonikaRUT::publish_sim_(uint16_t sim) {
  if (this->sim_select_ == nullptr || (sim != 1 && sim != 2))
    return;
  const char *label = sim == 2 ? "SIM 2" : "SIM 1";
  if (this->sim_select_->current_option() != label)
    this->sim_select_->publish_state(label);
}

void TeltonikaRUT::publish_text_(text_sensor::TextSensor *ts, const std::string &value) {
  if (ts == nullptr)
    return;
  if (ts->has_state() && ts->state == value)
    return;  // unveraendert, HA/API nicht fluten
  ts->publish_state(value);
}

void TeltonikaRUT::parse_read_(const Request &req, std::span<const uint8_t> data) {
  switch (req.block) {
    case Block::SYSTEM: {
      publish_u32(this->uptime_sensor_, data, 0);
      if (this->signal_strength_sensor_ != nullptr)
        this->signal_strength_sensor_->publish_state((float) (int32_t) get_u32(data, 2));
      if (this->temperature_sensor_ != nullptr)
        this->temperature_sensor_->publish_state((int32_t) get_u32(data, 4) / 10.0f);
      break;
    }
    case Block::NETWORK_OPERATOR: {
      this->publish_text_(this->network_operator_text_sensor_, get_str(data, 0, 16));
      break;
    }
    case Block::NETWORK_TYPE: {
      this->publish_text_(this->network_type_text_sensor_, get_str(data, 0, 16));
      break;
    }
    case Block::NETWORK_REG: {
      this->publish_text_(this->network_registration_text_sensor_, get_str(data, 0, 16));
      break;
    }
    case Block::INPUTS: {
      if (this->digital_input_binary_sensor_ != nullptr)
        this->digital_input_binary_sensor_->publish_state(get_u32(data, 0) != 0);
      if (this->isolated_input_binary_sensor_ != nullptr)
        this->isolated_input_binary_sensor_->publish_state(get_u32(data, 2) != 0);
      if (this->wan_ip_text_sensor_ != nullptr) {
        uint32_t ip = get_u32(data, 4);
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", (unsigned) ((ip >> 24) & 0xFF), (unsigned) ((ip >> 16) & 0xFF),
                      (unsigned) ((ip >> 8) & 0xFF), (unsigned) (ip & 0xFF));
        this->publish_text_(this->wan_ip_text_sensor_, buf);
      }
      if (this->analog_input_sensor_ != nullptr)
        this->analog_input_sensor_->publish_state((float) get_u32(data, 6));
      break;
    }
    case Block::GPS_POS: {
      const float lat = get_f32(data, 0);
      const float lon = get_f32(data, 2);
      // 0/0 heisst "kein Fix", nicht "Golf von Guinea"
      const bool has_fix = std::isfinite(lat) && std::isfinite(lon) && (lat != 0.0f || lon != 0.0f);
      if (this->gps_latitude_sensor_ != nullptr)
        this->gps_latitude_sensor_->publish_state(has_fix ? lat : NAN);
      if (this->gps_longitude_sensor_ != nullptr)
        this->gps_longitude_sensor_->publish_state(has_fix ? lon : NAN);
      if (this->gps_position_text_sensor_ != nullptr && has_fix) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.6f,%.6f", lat, lon);
        this->publish_text_(this->gps_position_text_sensor_, buf);
      }
      break;
    }
    case Block::GPS_INFO: {
      if (this->gps_speed_sensor_ != nullptr)
        this->gps_speed_sensor_->publish_state(parse_gps_speed(data, 0));
      publish_u32(this->gps_satellites_sensor_, data, 2);
      if (this->gps_accuracy_sensor_ != nullptr)
        this->gps_accuracy_sensor_->publish_state(get_f32(data, 4));
      break;
    }
    case Block::DATA_SIM1: {
      publish_u32(this->data_rx_today_sensor_, data, 0);
      publish_u32(this->data_tx_today_sensor_, data, 2);
      publish_u32(this->data_rx_week_sensor_, data, 4);
      publish_u32(this->data_tx_week_sensor_, data, 6);
      publish_u32(this->data_rx_month_sensor_, data, 8);
      publish_u32(this->data_tx_month_sensor_, data, 10);
      publish_u32(this->data_rx_24h_sensor_, data, 12);
      publish_u32(this->data_tx_24h_sensor_, data, 14);
      break;
    }
    case Block::DATA_SIM2: {
      publish_u32(this->data_rx_today_sim2_sensor_, data, 0);
      publish_u32(this->data_tx_today_sim2_sensor_, data, 2);
      publish_u32(this->data_rx_week_sim2_sensor_, data, 4);
      publish_u32(this->data_tx_week_sim2_sensor_, data, 6);
      publish_u32(this->data_rx_month_sim2_sensor_, data, 8);
      publish_u32(this->data_tx_month_sim2_sensor_, data, 10);
      publish_u32(this->data_rx_24h_sim2_sensor_, data, 12);
      publish_u32(this->data_tx_24h_sim2_sensor_, data, 14);
      break;
    }
    case Block::OUTPUTS: {
      this->publish_switch_(201, get_u16(data, 0) != 0);
      this->publish_switch_(202, get_u16(data, 1) != 0);
      break;
    }
    case Block::SIM: {
      const uint16_t sim = get_u16(data, 0);
      if (this->active_sim_sensor_ != nullptr)
        this->active_sim_sensor_->publish_state((float) sim);
      this->publish_sim_(sim);
      break;
    }
    case Block::IMEI: {
      // Kurz nach dem Booten kann die IMEI noch leer sein: dann im naechsten Zyklus erneut lesen
      const std::string imei = get_str(data, 0, 8);
      if (!imei.empty()) {
        this->publish_text_(this->imei_text_sensor_, imei);
        this->imei_read_ = true;
      }
      break;
    }
    case Block::IMSI: {
      this->publish_text_(this->imsi_text_sensor_, get_str(data, 0, 16));
      break;
    }
    case Block::TIME: {
      // Hinweis: float-Aufloesung bei Unix-Zeit ~2 min, reicht als Lebenszeichen der Router-Uhr
      publish_u32(this->router_time_sensor_, data, 0);
      break;
    }
    case Block::WRITE:
      break;
  }
}

void TeltonikaRUT::dump_config() {
  ESP_LOGCONFIG(TAG, "Teltonika RUT (Modbus RTU):");
  ESP_LOGCONFIG(TAG, "  Modbus-Adresse: %u", this->address_);
  ESP_LOGCONFIG(TAG, "  Langsames Intervall: %u ms", (unsigned) this->slow_update_interval_);
  LOG_UPDATE_INTERVAL(this);
  LOG_SENSOR("  ", "Uptime", this->uptime_sensor_);
  LOG_SENSOR("  ", "Signalstaerke", this->signal_strength_sensor_);
  LOG_SENSOR("  ", "Temperatur", this->temperature_sensor_);
  LOG_SENSOR("  ", "Analogeingang", this->analog_input_sensor_);
  LOG_SENSOR("  ", "Aktive SIM", this->active_sim_sensor_);
  LOG_SENSOR("  ", "Router-Zeit", this->router_time_sensor_);
  LOG_SENSOR("  ", "GPS Breite", this->gps_latitude_sensor_);
  LOG_SENSOR("  ", "GPS Laenge", this->gps_longitude_sensor_);
  LOG_SENSOR("  ", "GPS Geschwindigkeit", this->gps_speed_sensor_);
  LOG_SENSOR("  ", "GPS Satelliten", this->gps_satellites_sensor_);
  LOG_SENSOR("  ", "GPS Genauigkeit", this->gps_accuracy_sensor_);
  LOG_TEXT_SENSOR("  ", "Netzbetreiber", this->network_operator_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Netztyp", this->network_type_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Netzregistrierung", this->network_registration_text_sensor_);
  LOG_TEXT_SENSOR("  ", "WAN-IP", this->wan_ip_text_sensor_);
  LOG_TEXT_SENSOR("  ", "IMEI", this->imei_text_sensor_);
  LOG_TEXT_SENSOR("  ", "IMSI", this->imsi_text_sensor_);
  LOG_TEXT_SENSOR("  ", "GPS-Position", this->gps_position_text_sensor_);
  LOG_BINARY_SENSOR("  ", "Digitaler Eingang", this->digital_input_binary_sensor_);
  LOG_BINARY_SENSOR("  ", "Isolierter Eingang", this->isolated_input_binary_sensor_);
  LOG_BINARY_SENSOR("  ", "Verbindung", this->connected_binary_sensor_);
}

}  // namespace teltonika_rut
}  // namespace esphome
