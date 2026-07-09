#include "teltonika_rut.h"
#include "esphome/core/log.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace esphome {
namespace teltonika_rut {

static const char *const TAG = "teltonika_rut";

static const uint32_t RESPONSE_TIMEOUT_MS = 1500;
static const uint8_t MAX_ATTEMPTS = 2;       // 1 Versuch + 1 Retry (nur Lesezugriffe)
static const uint8_t FAILURES_FOR_WARNING = 3;
static const uint8_t FC_READ_HOLDING = 0x03;
static const uint8_t FC_WRITE_SINGLE = 0x06;
static const uint8_t FC_WRITE_MULTIPLE = 0x10;

// Teltonika liefert 32-Bit-Werte big-endian: hohes Wort zuerst (ABCD)
static uint16_t get_u16(const std::vector<uint8_t> &d, size_t reg) {
  return (uint16_t(d[reg * 2]) << 8) | uint16_t(d[reg * 2 + 1]);
}
static uint32_t get_u32(const std::vector<uint8_t> &d, size_t reg) {
  return (uint32_t(get_u16(d, reg)) << 16) | uint32_t(get_u16(d, reg + 1));
}
static float get_f32(const std::vector<uint8_t> &d, size_t reg) {
  uint32_t raw = get_u32(d, reg);
  float f;
  std::memcpy(&f, &raw, sizeof(f));
  return f;
}
static std::string get_str(const std::vector<uint8_t> &d, size_t reg, size_t count) {
  std::string s;
  for (size_t i = reg * 2; i < (reg + count) * 2 && i < d.size(); i++) {
    if (d[i] == 0)
      break;
    s += char(d[i]);
  }
  return s;
}
static void publish_u32(sensor::Sensor *s, const std::vector<uint8_t> &d, size_t reg) {
  if (s != nullptr)
    s->publish_state((float) get_u32(d, reg));
}

// GPS-Geschwindigkeit ist je nach RutOS-Firmware float oder u32 (km/h). Ein Versions-
// Register gibt es nicht, daher wertbasierte Erkennung: kleine Ganzzahlen ergeben als
// float interpretiert Denormals nahe 0, echte floats liegen im plausiblen Bereich.
static float parse_gps_speed(const std::vector<uint8_t> &d, size_t reg) {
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
  if (this->state_switches_.count(201) != 0 || this->state_switches_.count(202) != 0)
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
  if (this->busy_) {
    if (millis() - this->last_send_ > RESPONSE_TIMEOUT_MS) {
      this->busy_ = false;
      if (!this->queue_.empty()) {
        const Request &req = this->queue_.front();
        if (!req.write && this->attempts_ < MAX_ATTEMPTS) {
          ESP_LOGW(TAG, "Keine Antwort vom RUT (Register %u), wiederhole", req.addr + 1);
          // Anfrage bleibt vorn in der Queue und wird erneut gesendet
        } else {
          ESP_LOGW(TAG, "Keine Antwort vom RUT (Register %u), Anfrage verworfen", req.addr + 1);
          this->queue_.erase(this->queue_.begin());
          this->attempts_ = 0;
          this->handle_failure_(false);
        }
      }
    }
    return;
  }
  if (!this->queue_.empty())
    this->send_next_();
}

void TeltonikaRUT::handle_failure_(bool responded) {
  if (responded) {
    this->failed_requests_ = 0;
    this->status_clear_warning();
    return;
  }
  if (this->failed_requests_ < 255)
    this->failed_requests_++;
  if (this->failed_requests_ >= FAILURES_FOR_WARNING)
    this->status_set_warning("RUT antwortet nicht am RS485-Bus");
}

void TeltonikaRUT::enqueue_read_(Block block, uint16_t addr, uint16_t count) {
  Request req;
  req.write = false;
  req.block = block;
  req.addr = addr;
  req.count = count;
  this->queue_.push_back(req);
}

void TeltonikaRUT::queue_write(uint16_t reg, uint16_t value) {
  Request req;
  req.write = true;
  req.addr = reg;
  req.count = 1;
  req.value = value;
  this->queue_.insert(this->queue_.begin() + this->priority_pos_(), req);
}

void TeltonikaRUT::send_sms(const std::string &phone, const std::string &message) {
  ESP_LOGI(TAG, "Sende SMS an %s (%u Zeichen)", phone.c_str(), (unsigned) message.size());
  // Inhalt: 10 Register Rufnummer + 80 Register Text (ASCII, 2 Zeichen je Register)
  Request content;
  content.write = true;
  content.addr = REG_SMS_CONTENT;
  content.count = 90;
  content.payload.assign(180, 0);
  for (size_t i = 0; i < phone.size() && i < 20; i++)
    content.payload[i] = (uint8_t) phone[i];
  for (size_t i = 0; i < message.size() && i < 160; i++)
    content.payload[20 + i] = (uint8_t) message[i];

  Request trigger;
  trigger.write = true;
  trigger.addr = REG_SMS_TRIGGER;
  trigger.count = 1;
  trigger.value = 1;

  const size_t pos = this->priority_pos_();
  this->queue_.insert(this->queue_.begin() + pos, content);
  this->queue_.insert(this->queue_.begin() + pos + 1, trigger);
}

void TeltonikaRUT::send_next_() {
  if (this->busy_ || this->queue_.empty())
    return;
  const auto &req = this->queue_.front();
  if (req.write) {
    if (!req.payload.empty()) {
      this->send(FC_WRITE_MULTIPLE, req.addr, req.count, (uint8_t) req.payload.size(), req.payload.data());
    } else {
      uint8_t payload[2] = {uint8_t(req.value >> 8), uint8_t(req.value & 0xFF)};
      this->send(FC_WRITE_SINGLE, req.addr, 1, 2, payload);
    }
  } else {
    this->send(FC_READ_HOLDING, req.addr, req.count);
  }
  this->attempts_++;
  this->busy_ = true;
  this->last_send_ = millis();
}

void TeltonikaRUT::on_modbus_data(const std::vector<uint8_t> &data) {
  if (this->queue_.empty())
    return;
  Request req = this->queue_.front();
  this->queue_.erase(this->queue_.begin());
  this->busy_ = false;
  this->attempts_ = 0;
  this->handle_failure_(true);

  if (req.write)
    return;  // FC6/FC16-Echo, nichts zu parsen

  if (data.size() < size_t(req.count) * 2) {
    ESP_LOGW(TAG, "Antwort zu kurz: %u statt %u Bytes (Register %u)", (unsigned) data.size(),
             (unsigned) (req.count * 2), req.addr + 1);
    return;
  }
  this->parse_read_(req, data);
}

void TeltonikaRUT::on_modbus_error(uint8_t function_code, uint8_t exception_code) {
  if (!this->queue_.empty()) {
    ESP_LOGW(TAG, "Modbus-Fehler: FC=0x%02X Exception=0x%02X (Register %u)", function_code, exception_code,
             this->queue_.front().addr + 1);
    this->queue_.erase(this->queue_.begin());
  }
  this->busy_ = false;
  this->attempts_ = 0;
  // Exception = Geraet hat geantwortet, der Bus funktioniert
  this->handle_failure_(true);
}

void TeltonikaRUT::publish_text_(text_sensor::TextSensor *ts, const std::string &value) {
  if (ts == nullptr)
    return;
  if (ts->has_state() && ts->state == value)
    return;  // unveraendert, HA/API nicht fluten
  ts->publish_state(value);
}

void TeltonikaRUT::parse_read_(const Request &req, const std::vector<uint8_t> &data) {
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
      if (this->gps_latitude_sensor_ != nullptr)
        this->gps_latitude_sensor_->publish_state(lat);
      if (this->gps_longitude_sensor_ != nullptr)
        this->gps_longitude_sensor_->publish_state(lon);
      if (this->gps_position_text_sensor_ != nullptr && std::isfinite(lat) && std::isfinite(lon) &&
          (lat != 0.0f || lon != 0.0f)) {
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
      auto it = this->state_switches_.find(201);
      if (it != this->state_switches_.end())
        it->second->publish_state(get_u16(data, 0) != 0);
      it = this->state_switches_.find(202);
      if (it != this->state_switches_.end())
        it->second->publish_state(get_u16(data, 1) != 0);
      break;
    }
    case Block::SIM: {
      const uint16_t sim = get_u16(data, 0);
      if (this->active_sim_sensor_ != nullptr)
        this->active_sim_sensor_->publish_state((float) sim);
      if (this->sim_select_ != nullptr && (sim == 1 || sim == 2)) {
        const std::string label = sim == 2 ? "SIM 2" : "SIM 1";
        if (this->sim_select_->state != label)
          this->sim_select_->publish_state(label);
      }
      break;
    }
    case Block::IMEI: {
      this->publish_text_(this->imei_text_sensor_, get_str(data, 0, 8));
      this->imei_read_ = true;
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
}

}  // namespace teltonika_rut
}  // namespace esphome
