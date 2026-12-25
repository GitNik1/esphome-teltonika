#pragma once

#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/components/modbus/modbus.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/button/button.h"
#include "esphome/components/select/select.h"

#include <span>
#include <string>
#include <utility>
#include <vector>

namespace esphome {
namespace teltonika_rut {

// Register-Bloecke; Adressen sind On-Wire-Adressen (= Teltonika-Registernummer - 1)
enum class Block : uint8_t {
  SYSTEM = 0,        // 1: Uptime u32, 3: RSSI i32 (dBm), 5: Temperatur i32 (0.1 °C)
  NETWORK_REG,       // 103: Netzregistrierung, ASCII, 16 Register
  NETWORK_OPERATOR,  // 23: ASCII, 16 Register
  NETWORK_TYPE,      // 119: ASCII, 16 Register
  INPUTS,            // 135: DIN u32, 137: ISO-IN u32, 139: WAN-IP u32, 141: AIN u32
  GPS_POS,           // 143: Breite f32, 145: Laenge f32
  GPS_INFO,          // 179: Geschwindigkeit f32/u32, 181: Satelliten u32, 183: Genauigkeit f32
  DATA_SIM1,         // 185..200: RX/TX heute, Woche, Monat, 24h (je u32, Bytes)
  DATA_SIM2,         // 300..315: RX/TX heute, Woche, Monat, 24h (je u32, Bytes)
  OUTPUTS,           // 201: DOUT1 u16, 202: Relais u16
  SIM,               // 205: aktive SIM u16 (1/2, schreibbar: 1/2/0=wechseln)
  IMEI,              // 328: Modem-ID/IMEI, ASCII, 8 Register
  IMSI,              // 348: ASCII, 16 Register
  TIME,              // 364: Unix-Timestamp u32
  WRITE,             // Platzhalter fuer Schreibzugriffe
};

static const uint16_t REG_SIM_SELECT = 205;
static const uint16_t REG_REBOOT = 206;
static const uint16_t REG_SMS_TRIGGER = 396;
static const uint16_t REG_SMS_CONTENT = 397;  // 10 Register Rufnummer + 80 Register Text

struct Request {
  bool write{false};
  Block block{Block::WRITE};
  uint16_t addr{0};
  uint16_t count{0};              // Anzahl zu lesender Register
  uint16_t value{0};              // Schreibwert (FC6)
  std::vector<uint16_t> payload;  // Registerwerte fuer FC16, sonst leer
  bool retry{true};               // bei Timeout wiederholen (nur, wenn doppeltes Ausfuehren harmlos ist)
  bool needs_previous{false};     // entfaellt, wenn die vorherige Anfrage scheitert (SMS-Trigger)
};

class TeltonikaRUT : public PollingComponent, public modbus::ModbusClientDevice {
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
  SUB_SENSOR(router_time)
  SUB_SENSOR(data_rx_today)
  SUB_SENSOR(data_tx_today)
  SUB_SENSOR(data_rx_week)
  SUB_SENSOR(data_tx_week)
  SUB_SENSOR(data_rx_month)
  SUB_SENSOR(data_tx_month)
  SUB_SENSOR(data_rx_24h)
  SUB_SENSOR(data_tx_24h)
  SUB_SENSOR(data_rx_today_sim2)
  SUB_SENSOR(data_tx_today_sim2)
  SUB_SENSOR(data_rx_week_sim2)
  SUB_SENSOR(data_tx_week_sim2)
  SUB_SENSOR(data_rx_month_sim2)
  SUB_SENSOR(data_tx_month_sim2)
  SUB_SENSOR(data_rx_24h_sim2)
  SUB_SENSOR(data_tx_24h_sim2)

  SUB_TEXT_SENSOR(network_operator)
  SUB_TEXT_SENSOR(network_type)
  SUB_TEXT_SENSOR(network_registration)
  SUB_TEXT_SENSOR(wan_ip)
  SUB_TEXT_SENSOR(imei)
  SUB_TEXT_SENSOR(imsi)
  SUB_TEXT_SENSOR(gps_position)

  SUB_BINARY_SENSOR(digital_input)
  SUB_BINARY_SENSOR(isolated_input)
  SUB_BINARY_SENSOR(connected)

  void update() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // Der Modbus-Hub meldet jede angenommene Anfrage mit genau einem dieser Aufrufe ab
  void on_response(std::span<const uint8_t> request_pdu, std::span<const uint8_t> response_pdu) override;
  void on_error(std::span<const uint8_t> request_pdu, modbus::ExceptionCode exception_code) override;
  bool on_no_response(std::span<const uint8_t> request_pdu) override;
  void on_not_sent(std::span<const uint8_t> request_pdu) override;

  void set_slow_update_interval(uint32_t ms) { this->slow_update_interval_ = ms; }
  void set_sim_select(select::Select *sel) { this->sim_select_ = sel; }
  // Schalter bekommen ihren Zustand nach bestaetigtem Schreibzugriff, 201/202 zusaetzlich per Ruecklesen
  void register_state_switch(uint16_t reg, switch_::Switch *sw) { this->state_switches_.emplace_back(reg, sw); }

  // FC6-Schreibzugriff einreihen (von Switches/Buttons/Select genutzt)
  void queue_write(uint16_t reg, uint16_t value);
  // SMS ueber den Router verschicken: Inhalt (FC16) + Trigger (FC6)
  void send_sms(const std::string &phone, const std::string &message);

 protected:
  void enqueue_read_(Block block, uint16_t addr, uint16_t count);
  void enqueue_write_(Request req);
  void send_next_();
  void parse_read_(const Request &req, std::span<const uint8_t> data);
  void publish_text_(text_sensor::TextSensor *ts, const std::string &value);
  void publish_switch_(uint16_t reg, bool state);
  void publish_sim_(uint16_t sim);
  bool has_state_switch_(uint16_t reg) const;
  // Gehoert die Rueckmeldung des Hubs zur laufenden Anfrage (vorderster Eintrag)?
  bool is_current_(std::span<const uint8_t> request_pdu) const;
  // Laufende Anfrage abschliessen und aus der Queue nehmen
  Request finish_current_();
  // Gescheiterten Schreibzugriff melden, abhaengige Folgeanfrage verwerfen
  void write_failed_(const Request &req);
  void handle_online_();
  void handle_no_response_();
  // Messwerte auf unbekannt setzen, damit HA bei Ausfall keine alten Werte zeigt
  void invalidate_states_();

  // Vorn die laufende Anfrage (falls busy_), dann Schreib-, dann Lesezugriffe
  std::vector<Request> queue_;
  std::vector<std::pair<uint16_t, switch_::Switch *>> state_switches_;
  select::Select *sim_select_{nullptr};
  uint32_t slow_update_interval_{300000};
  uint32_t last_slow_poll_{0};
  bool slow_polled_once_{false};
  bool imei_read_{false};
  bool busy_{false};            // vorderste Anfrage liegt beim Modbus-Hub
  bool offline_{false};         // Router antwortet anhaltend nicht
  uint8_t attempts_{0};         // unbeantwortete Versuche der aktuellen Anfrage
  uint8_t failed_requests_{0};  // aufeinanderfolgende endgueltig verworfene Anfragen
};

class TeltonikaSwitch : public switch_::Switch, public Parented<TeltonikaRUT> {
 public:
  void set_write_register(uint16_t reg) { this->register_ = reg; }

 protected:
  // Der Zustand wird erst veroeffentlicht, wenn der Router den Schreibzugriff bestaetigt hat
  void write_state(bool state) override { this->parent_->queue_write(this->register_, state ? 1 : 0); }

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

class TeltonikaSimSelect : public select::Select, public Parented<TeltonikaRUT> {
 protected:
  // Auch hier: Zustand erst nach Bestaetigung durch den Router
  void control(const std::string &value) override {
    this->parent_->queue_write(REG_SIM_SELECT, value == "SIM 2" ? 2 : 1);
  }
};

template<typename... Ts> class SendSmsAction : public Action<Ts...>, public Parented<TeltonikaRUT> {
 public:
  TEMPLATABLE_VALUE(std::string, phone)
  TEMPLATABLE_VALUE(std::string, message)

  void play(const Ts &...x) override { this->parent_->send_sms(this->phone_.value(x...), this->message_.value(x...)); }
};

}  // namespace teltonika_rut
}  // namespace esphome
