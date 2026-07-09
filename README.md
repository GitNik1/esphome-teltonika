# esphome-teltonika

ESPHome External Component `teltonika_rut` — liest einen **Teltonika RUT-Router (z. B. RUT976)**
über **RS485 / Modbus RTU** aus und kann Einstellungen schreiben (Ausgänge, WLAN, SIM, Reboot).

Der Router arbeitet dabei als **Modbus Serial Server (RTU-Slave)**, der ESP als Master.

## Voraussetzungen am Router (RutOS)

`Services → Modbus → Modbus Serial Server` (RS485-Instanz):

- **Enable**: an
- **Device**: RS485
- **Slave ID**: 1 (muss zu `address` in der ESPHome-Config passen; ID 0 = antwortet auf alles)
- **Baud rate**: 9600, **Data bits**: 8, **Parity**: None, **Stop bits**: 1, **Flow control**: None

## Verdrahtung (RUT976, 6-poliger RS485-Klemmblock)

| Pin | Signal | Bedeutung |
|-----|--------|-----------|
| 1 | D_N | Driver − (Senden) |
| 2 | R_N | Receiver − (Empfangen) |
| 3 | GND | Masse |
| 4 | D_P | Driver + (Senden) |
| 5 | R_P | Receiver + (Empfangen) |
| 6 | NC | Spannungseingang 9–30 V DC (optional) |

**2-Draht Half-Duplex (Standard, z. B. mit MAX485/XY-017 am ESP):**
am Router **D_P mit R_P** und **D_N mit R_N** brücken. Das gebrückte Paar ist der Bus:
`D_P/R_P` ↔ Transceiver **A(+)**, `D_N/R_N` ↔ Transceiver **B(−)**, GND ↔ GND.
120-Ω-Terminierung an beiden Busenden, verdrilltes Kabel.

## ESPHome-Konfiguration

```yaml
external_components:
  - source: github://GitNik1/esphome-teltonika@main
    components: [teltonika_rut]

uart:
  id: uart_rs485
  tx_pin: GPIO17
  rx_pin: GPIO16
  baud_rate: 9600

modbus:
  id: modbus_bus
  uart_id: uart_rs485
  # flow_control_pin: GPIO4   # nur bei Transceivern mit DE/RE-Pin

teltonika_rut:
  id: rut976
  modbus_id: modbus_bus
  address: 1
  update_interval: 30s

sensor:
  - platform: teltonika_rut
    teltonika_rut_id: rut976
    signal_strength:
      name: "RUT Signal"
    temperature:
      name: "RUT Temperatur"
    uptime:
      name: "RUT Uptime"
    active_sim:
      name: "RUT aktive SIM"
    gps_latitude:
      name: "RUT GPS Breite"
    gps_longitude:
      name: "RUT GPS Länge"
    gps_speed:
      name: "RUT GPS Geschwindigkeit"
    gps_satellites:
      name: "RUT GPS Satelliten"
    gps_accuracy:
      name: "RUT GPS Genauigkeit"
    data_rx_today:
      name: "RUT Daten RX heute"
    data_tx_today:
      name: "RUT Daten TX heute"
    data_rx_month:
      name: "RUT Daten RX Monat"
    data_tx_month:
      name: "RUT Daten TX Monat"
    analog_input:
      name: "RUT Analogeingang"

text_sensor:
  - platform: teltonika_rut
    teltonika_rut_id: rut976
    network_operator:
      name: "RUT Netzbetreiber"
    network_type:
      name: "RUT Netztyp"
    wan_ip:
      name: "RUT WAN IP"

binary_sensor:
  - platform: teltonika_rut
    teltonika_rut_id: rut976
    digital_input:
      name: "RUT Digitaleingang"
    isolated_input:
      name: "RUT isolierter Eingang"

switch:
  - platform: teltonika_rut
    teltonika_rut_id: rut976
    output:
      name: "RUT Ausgang DOUT1"
    relay:
      name: "RUT Relais DOUT2"
    # Vorsicht: schaltet Funktionen des Routers hart ab!
    # wifi:
    #   name: "RUT WLAN"
    # mobile_data:
    #   name: "RUT Mobile Daten"

button:
  - platform: teltonika_rut
    teltonika_rut_id: rut976
    reboot:
      name: "RUT Neustart"
    # use_sim_1: { name: "RUT SIM 1" }
    # use_sim_2: { name: "RUT SIM 2" }
    # toggle_sim: { name: "RUT SIM wechseln" }
```

Alle Sensoren/Schalter sind optional — abgefragt werden nur die Registerblöcke,
für die auch etwas konfiguriert ist.

## Register-Mapping (Teltonika-Registernummern)

| Wert | Register | Typ |
|---|---|---|
| Uptime | 2 | u32, Sekunden |
| Signalstärke (RSSI) | 4 | i32, dBm |
| Temperatur | 6 | i32, 0,1 °C |
| Netzbetreiber | 24 | ASCII, 16 Register |
| Netztyp | 120 | ASCII, 16 Register |
| Digitaler Eingang | 136 | u32 |
| Isolierter Eingang | 138 | u32 |
| WAN-IP | 140 | u32 |
| Analogeingang | 142 | u32 |
| GPS Breite/Länge | 144/146 | f32 |
| GPS Geschw./Sat./Genauigkeit | 180/182/184 | f32/u32/f32 |
| Daten RX/TX heute (SIM1) | 186/188 | u32, Bytes |
| Daten RX/TX Monat (SIM1) | 194/196 | u32, Bytes |
| DOUT1 / Relais (Status + Schalten) | 202/203 | u16 |
| WLAN / Mobile Daten (nur Schalten) | 204/205 | u16 |
| Aktive SIM (Status), SIM wählen | 206 | u16 |
| Reboot | 207 | u16, Wert 1 |

Hinweis: Das Mapping entspricht dem RUT9xx-/RutOS-Standard
([Teltonika-Wiki: RUT976 Modbus](https://wiki.teltonika-networks.com/view/RUT976_Modbus)).
Je nach Firmware-Stand können einzelne Register abweichen — bei unplausiblen Werten
die Registertabelle der installierten RutOS-Version prüfen.

## Lizenz

MIT
