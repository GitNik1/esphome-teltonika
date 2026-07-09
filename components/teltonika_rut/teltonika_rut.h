#pragma once

#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/components/modbus/modbus.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/button/button.h"

#include <map>
#include <vector>

namespace esphome {
namespace teltonika_rut {

// Register-Bloecke; Adressen sind On-Wire-Adressen (= Teltonika-Registernummer - 1)
enum class Block : uint8_t {
  SYSTEM = 0,        // 1: Uptime u32, 3: RSSI i32 (dBm), 5: Temperatur i32 (0.1 °C)
  NETWORK_OPERATOR,  // 23: ASCII, 16 Register
  NETWORK_TYPE,      // 119: ASCII, 16 Register
  INPUTS,            // 135: DIN u32, 137: ISO-IN u32, 139: WAN-IP u32, 141: AIN u32
  GPS_POS,           // 143: Breite f32, 145: Laenge f32
  GPS_INFO,          // 179: Geschwindigkeit f32, 181: Satelliten u32, 183: Genauigkeit f32
  DATA_TODAY,        // 185: RX u32, 187: TX u32 (SIM1, heute)
  DATA_MONTH,        // 193: RX u32, 195: TX u32 (SIM1, aktueller Monat)
  OUTPUTS,           // 201: DOUT1 u16, 202: Relais u16
  SIM,               // 205: aktive SIM u16
};

struct Request {
  bool write;
  Block block;
  uint16_t addr;
  uint16_t count;  // Anzahl Register (nur read)
  uint16_t value;  // Schreibwert (nur write)
};

class TeltonikaRUT : public PollingComponent, public modbus::ModbusDevice {
 public:
  SUB_SENSOR(uptime)
  SUB_SENSOR(signal_strength)
  SUB_SENSOR(temperature)
  SUB_SENSOR(analog_input)
  SUB_SENSOR(active_sim)
  SUB_SENSOR(gps_latitude)
  SUB_SENSOR(gps_longitude)
  SUB_SENSOR(gps_speed)
  SUB_SENSOR(gps_satellites)
  SUB_SENSOR(gps_accuracy)
  SUB_SENSOR(data_rx_today)
  SUB_SENSOR(data_tx_today)
  SUB_SENSOR(data_rx_month)
  SUB_SENSOR(data_tx_month)

  SUB_TEXT_SENSOR(network_operator)
  SUB_TEXT_SENSOR(network_type)
  SUB_TEXT_SENSOR(wan_ip)

  SUB_BINARY_SENSOR(digital_input)
  SUB_BINARY_SENSOR(isolated_input)

  void update() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void on_modbus_data(const std::vector<uint8_t> &data) override;
  void on_modbus_error(uint8_t function_code, uint8_t exception_code) override;

  // Schalter, deren Zustand aus dem OUTPUTS-Block zurueckgelesen wird (Register 201/202)
  void register_state_switch(uint16_t reg, switch_::Switch *sw) { this->state_switches_[reg] = sw; }
  // FC6-Schreibzugriff einreihen (von Switches/Buttons genutzt)
  void queue_write(uint16_t reg, uint16_t value);

 protected:
  void enqueue_read_(Block block, uint16_t addr, uint16_t count);
  void send_next_();
  void parse_read_(const Request &req, const std::vector<uint8_t> &data);

  std::vector<Request> queue_;
  std::map<uint16_t, switch_::Switch *> state_switches_;
  bool busy_{false};
  uint32_t last_send_{0};
};

class TeltonikaSwitch : public switch_::Switch, public Parented<TeltonikaRUT> {
 public:
  void set_write_register(uint16_t reg) { this->register_ = reg; }

 protected:
  void write_state(bool state) override {
    this->parent_->queue_write(this->register_, state ? 1 : 0);
    this->publish_state(state);
  }

  uint16_t register_{0};
};

class TeltonikaButton : public button::Button, public Parented<TeltonikaRUT> {
 public:
  void set_write_register(uint16_t reg) { this->register_ = reg; }
  void set_write_value(uint16_t value) { this->value_ = value; }

 protected:
  void press_action() override { this->parent_->queue_write(this->register_, this->value_); }

  uint16_t register_{0};
  uint16_t value_{1};
};

}  // namespace teltonika_rut
}  // namespace esphome
