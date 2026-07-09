#include "teltonika_rut.h"
#include "esphome/core/log.h"

#include <cstdio>
#include <cstring>

namespace esphome {
namespace teltonika_rut {

static const char *const TAG = "teltonika_rut";

static const uint32_t RESPONSE_TIMEOUT_MS = 1500;
static const uint8_t FC_READ_HOLDING = 0x03;
static const uint8_t FC_WRITE_SINGLE = 0x06;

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

void TeltonikaRUT::update() {
  if (!this->queue_.empty()) {
    ESP_LOGW(TAG, "Vorheriger Abfragezyklus noch nicht fertig (%u Anfragen offen), Zyklus uebersprungen",
             (unsigned) this->queue_.size());
    return;
  }

  if (this->uptime_sensor_ != nullptr || this->signal_strength_sensor_ != nullptr ||
      this->temperature_sensor_ != nullptr)
    this->enqueue_read_(Block::SYSTEM, 1, 6);
  if (this->network_operator_text_sensor_ != nullptr)
    this->enqueue_read_(Block::NETWORK_OPERATOR, 23, 16);
  if (this->network_type_text_sensor_ != nullptr)
    this->enqueue_read_(Block::NETWORK_TYPE, 119, 16);
  if (this->digital_input_binary_sensor_ != nullptr || this->isolated_input_binary_sensor_ != nullptr ||
      this->wan_ip_text_sensor_ != nullptr || this->analog_input_sensor_ != nullptr)
    this->enqueue_read_(Block::INPUTS, 135, 8);
  if (this->gps_latitude_sensor_ != nullptr || this->gps_longitude_sensor_ != nullptr)
    this->enqueue_read_(Block::GPS_POS, 143, 4);
  if (this->gps_speed_sensor_ != nullptr || this->gps_satellites_sensor_ != nullptr ||
      this->gps_accuracy_sensor_ != nullptr)
    this->enqueue_read_(Block::GPS_INFO, 179, 6);
  if (this->data_rx_today_sensor_ != nullptr || this->data_tx_today_sensor_ != nullptr)
    this->enqueue_read_(Block::DATA_TODAY, 185, 4);
  if (this->data_rx_month_sensor_ != nullptr || this->data_tx_month_sensor_ != nullptr)
    this->enqueue_read_(Block::DATA_MONTH, 193, 4);
  if (this->state_switches_.count(201) != 0 || this->state_switches_.count(202) != 0)
    this->enqueue_read_(Block::OUTPUTS, 201, 2);
  if (this->active_sim_sensor_ != nullptr)
    this->enqueue_read_(Block::SIM, 205, 1);
}

void TeltonikaRUT::loop() {
  if (this->busy_) {
    if (millis() - this->last_send_ > RESPONSE_TIMEOUT_MS) {
      if (!this->queue_.empty()) {
        ESP_LOGW(TAG, "Keine Antwort vom RUT (Register %u), Anfrage verworfen", this->queue_.front().addr + 1);
        this->queue_.erase(this->queue_.begin());
      }
      this->busy_ = false;
    }
    return;
  }
  if (!this->queue_.empty())
    this->send_next_();
}

void TeltonikaRUT::enqueue_read_(Block block, uint16_t addr, uint16_t count) {
  this->queue_.push_back(Request{false, block, addr, count, 0});
}

void TeltonikaRUT::queue_write(uint16_t reg, uint16_t value) {
  // Schreibzugriffe vor wartende Lesezugriffe einreihen, aber hinter die laufende Anfrage
  auto pos = this->queue_.begin();
  if (this->busy_ && !this->queue_.empty())
    ++pos;
  this->queue_.insert(pos, Request{true, Block::SYSTEM, reg, 1, value});
}

void TeltonikaRUT::send_next_() {
  if (this->busy_ || this->queue_.empty())
    return;
  const auto &req = this->queue_.front();
  if (req.write) {
    uint8_t payload[2] = {uint8_t(req.value >> 8), uint8_t(req.value & 0xFF)};
    this->send(FC_WRITE_SINGLE, req.addr, 1, 2, payload);
  } else {
    this->send(FC_READ_HOLDING, req.addr, req.count);
  }
  this->busy_ = true;
  this->last_send_ = millis();
}

void TeltonikaRUT::on_modbus_data(const std::vector<uint8_t> &data) {
  if (this->queue_.empty())
    return;
  Request req = this->queue_.front();
  this->queue_.erase(this->queue_.begin());
  this->busy_ = false;

  if (req.write)
    return;  // FC6-Echo, nichts zu parsen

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
}

void TeltonikaRUT::parse_read_(const Request &req, const std::vector<uint8_t> &data) {
  switch (req.block) {
    case Block::SYSTEM: {
      if (this->uptime_sensor_ != nullptr)
        this->uptime_sensor_->publish_state((float) get_u32(data, 0));
      if (this->signal_strength_sensor_ != nullptr)
        this->signal_strength_sensor_->publish_state((float) (int32_t) get_u32(data, 2));
      if (this->temperature_sensor_ != nullptr)
        this->temperature_sensor_->publish_state((int32_t) get_u32(data, 4) / 10.0f);
      break;
    }
    case Block::NETWORK_OPERATOR: {
      if (this->network_operator_text_sensor_ != nullptr)
        this->network_operator_text_sensor_->publish_state(get_str(data, 0, 16));
      break;
    }
    case Block::NETWORK_TYPE: {
      if (this->network_type_text_sensor_ != nullptr)
        this->network_type_text_sensor_->publish_state(get_str(data, 0, 16));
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
        this->wan_ip_text_sensor_->publish_state(buf);
      }
      if (this->analog_input_sensor_ != nullptr)
        this->analog_input_sensor_->publish_state((float) get_u32(data, 6));
      break;
    }
    case Block::GPS_POS: {
      if (this->gps_latitude_sensor_ != nullptr)
        this->gps_latitude_sensor_->publish_state(get_f32(data, 0));
      if (this->gps_longitude_sensor_ != nullptr)
        this->gps_longitude_sensor_->publish_state(get_f32(data, 2));
      break;
    }
    case Block::GPS_INFO: {
      if (this->gps_speed_sensor_ != nullptr)
        this->gps_speed_sensor_->publish_state(get_f32(data, 0));
      if (this->gps_satellites_sensor_ != nullptr)
        this->gps_satellites_sensor_->publish_state((float) get_u32(data, 2));
      if (this->gps_accuracy_sensor_ != nullptr)
        this->gps_accuracy_sensor_->publish_state(get_f32(data, 4));
      break;
    }
    case Block::DATA_TODAY: {
      if (this->data_rx_today_sensor_ != nullptr)
        this->data_rx_today_sensor_->publish_state((float) get_u32(data, 0));
      if (this->data_tx_today_sensor_ != nullptr)
        this->data_tx_today_sensor_->publish_state((float) get_u32(data, 2));
      break;
    }
    case Block::DATA_MONTH: {
      if (this->data_rx_month_sensor_ != nullptr)
        this->data_rx_month_sensor_->publish_state((float) get_u32(data, 0));
      if (this->data_tx_month_sensor_ != nullptr)
        this->data_tx_month_sensor_->publish_state((float) get_u32(data, 2));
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
      if (this->active_sim_sensor_ != nullptr)
        this->active_sim_sensor_->publish_state((float) get_u16(data, 0));
      break;
    }
  }
}

void TeltonikaRUT::dump_config() {
  ESP_LOGCONFIG(TAG, "Teltonika RUT (Modbus RTU):");
  ESP_LOGCONFIG(TAG, "  Modbus-Adresse: %u", this->address_);
  LOG_UPDATE_INTERVAL(this);
  LOG_SENSOR("  ", "Uptime", this->uptime_sensor_);
  LOG_SENSOR("  ", "Signalstaerke", this->signal_strength_sensor_);
  LOG_SENSOR("  ", "Temperatur", this->temperature_sensor_);
  LOG_SENSOR("  ", "Analogeingang", this->analog_input_sensor_);
  LOG_SENSOR("  ", "Aktive SIM", this->active_sim_sensor_);
  LOG_SENSOR("  ", "GPS Breite", this->gps_latitude_sensor_);
  LOG_SENSOR("  ", "GPS Laenge", this->gps_longitude_sensor_);
  LOG_SENSOR("  ", "GPS Geschwindigkeit", this->gps_speed_sensor_);
  LOG_SENSOR("  ", "GPS Satelliten", this->gps_satellites_sensor_);
  LOG_SENSOR("  ", "GPS Genauigkeit", this->gps_accuracy_sensor_);
  LOG_SENSOR("  ", "Daten RX heute", this->data_rx_today_sensor_);
  LOG_SENSOR("  ", "Daten TX heute", this->data_tx_today_sensor_);
  LOG_SENSOR("  ", "Daten RX Monat", this->data_rx_month_sensor_);
  LOG_SENSOR("  ", "Daten TX Monat", this->data_tx_month_sensor_);
  LOG_TEXT_SENSOR("  ", "Netzbetreiber", this->network_operator_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Netztyp", this->network_type_text_sensor_);
  LOG_TEXT_SENSOR("  ", "WAN-IP", this->wan_ip_text_sensor_);
  LOG_BINARY_SENSOR("  ", "Digitaler Eingang", this->digital_input_binary_sensor_);
  LOG_BINARY_SENSOR("  ", "Isolierter Eingang", this->isolated_input_binary_sensor_);
}

}  // namespace teltonika_rut
}  // namespace esphome
