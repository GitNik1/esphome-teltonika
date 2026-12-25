# esphome-teltonika

![Build](https://github.com/GitNik1/esphome-teltonika/actions/workflows/build.yml/badge.svg)

ESPHome External Component `teltonika_rut` — liest einen **Teltonika RUT-Router (z. B. RUT976)**
über **RS485 / Modbus RTU** aus und kann Einstellungen schreiben (Ausgänge, WLAN, SIM, Reboot)
sowie **SMS über den Router verschicken**.

Der Router arbeitet dabei als **Modbus Serial Server (RTU-Slave)**, der ESP als Master.
Das Register-Mapping entspricht dem RutOS-Standard der RUT9xx-Serie und sollte auch auf
RUTX-Geräten funktionieren (gleiche Modbus-Tabelle, ungetestet).

Benötigt **ESPHome 2026.8.0 oder neuer** (Modbus-Client-API).

**Robustheit:** Anfragen werden bei Timeout einmal wiederholt (außer Neustart, SIM-Wechsel per
`toggle_sim` und SMS-Versand, die sonst doppelt laufen könnten). Bleiben drei Anfragen in Folge
unbeantwortet, gilt der Router als offline: Der Binary-Sensor `connected` geht auf „getrennt“,
Messwerte und Eingänge werden in HA „unbekannt“. Textsensoren, Schalter und die SIM-Auswahl
behalten ihren letzten Stand. Sobald der Router wieder antwortet, werden alle Werte neu gelesen.

Schalter und SIM-Auswahl ändern ihren Zustand erst, wenn der Router den Schreibbefehl bestätigt
hat (typisch nach ein bis zwei Sekunden). Schlägt das Schreiben fehl, bleibt der alte Zustand
stehen und im Log erscheint ein Fehler.

Selten veränderliche Werte (Netzinfos, Datenzähler, IMSI) werden nur alle
`slow_update_interval` gelesen, die IMEI nur einmal. Textsensoren publizieren nur bei
Änderung.

## Voraussetzungen am Router (RutOS)

`Services → Modbus → Modbus Serial Server` (RS485-Instanz):

- **Enable**: an
- **Device**: RS485
- **Slave ID**: 1 (muss zu `address` in der ESPHome-Config passen; ID 0 = antwortet auf alles,
  `address` selbst muss aber zwischen 1 und 247 liegen)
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
  update_interval: 30s        # schnelle Werte: Signal, GPS, I/O, SIM
  slow_update_interval: 5min  # langsame Werte: Netzinfos, Datenzaehler, IMSI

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
    # weitere Zaehler: data_rx_week/-_tx_week, data_rx_24h/-_tx_24h,
    # alle auch fuer SIM2 mit Suffix _sim2 (z. B. data_rx_month_sim2)
    router_time:
      name: "RUT Zeit"        # Unix-Timestamp der Router-Uhr (float-Aufloesung ~2 min)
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
    network_registration:
      name: "RUT Netzregistrierung"
    imei:
      name: "RUT IMEI"
    imsi:
      name: "RUT IMSI"
    gps_position:
      name: "RUT GPS Position"   # "lat,lon" — direkt fuer HA device_tracker nutzbar

select:
  - platform: teltonika_rut
    teltonika_rut_id: rut976
    active_sim:
      name: "RUT SIM"            # SIM 1 / SIM 2, mit Zustands-Ruecklesen

binary_sensor:
  - platform: teltonika_rut
    teltonika_rut_id: rut976
    digital_input:
      name: "RUT Digitaleingang"
    isolated_input:
      name: "RUT isolierter Eingang"
    connected:
      name: "RUT verbunden"      # aus, wenn der Router am RS485-Bus nicht mehr antwortet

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

## SMS über den Router verschicken

Der RUT kann per Modbus SMS senden — als ESPHome-Aktion in jeder Automation nutzbar,
auch ohne Internet (z. B. Alarm aus dem Camper):

```yaml
on_...:
  - teltonika_rut.send_sms:
      id: rut976
      phone: "+491701234567"
      message: !lambda 'return "Batterie niedrig: " + to_string(id(batt).state) + " V";'
```

Rufnummer max. 20 Zeichen, Text max. 160 Zeichen (ASCII). Intern wird der Inhalt per
FC16 in die Register 398 ff. geschrieben und der Versand über Register 397 ausgelöst — aber nur,
wenn der Router den Inhalt bestätigt hat. Scheitert einer der beiden Schritte, wird die SMS nicht
wiederholt und im Log steht `SMS-Versand fehlgeschlagen`.

## GPS als device_tracker in Home Assistant

Der Textsensor `gps_position` liefert `"lat,lon"` und behält ohne GPS-Fix die letzte Position
(`gps_latitude`/`gps_longitude` werden dann „unbekannt“). In HA daraus einen Tracker machen:

```yaml
# HA configuration.yaml
device_tracker:
  - platform: see  # oder via Automation device_tracker.see mit gps: aus dem Sensor
```

Einfachste Variante: eine HA-Automation, die bei Änderung von
`sensor.rut_gps_position` den Dienst `device_tracker.see` mit den gesplitteten
Koordinaten aufruft.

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

Weitere gelesene Register: Netzregistrierung (104), IMEI/Modem-ID (329), IMSI (349),
Unix-Zeit (365), Datenzähler Woche/24h SIM1 (190–200) und SIM2 (301–316).

Hinweis: Das Mapping entspricht dem RUT9xx-/RutOS-Standard
([Teltonika-Wiki: RUT976 Modbus](https://wiki.teltonika-networks.com/view/RUT976_Modbus)).
Ein Firmware-Versions-Register gibt es nicht; wo Firmwares sich unterscheiden
(GPS-Geschwindigkeit float vs. integer), erkennt die Komponente das Format automatisch
anhand des Wertes. Datenzähler sind laut Wiki in Bytes. Bei unplausiblen Werten die
Registertabelle der installierten RutOS-Version prüfen.

## Troubleshooting

- **Gar keine Antwort** (Log: `Keine Antwort vom RUT`): A/B vertauscht? D_P/R_P- und
  D_N/R_N-Brücken gesetzt (2-Draht)? Slave-ID im Router = `address` in der Config?
  Baudrate/Parität identisch? Modbus Serial Server im Router überhaupt aktiviert?
- **Antworten kommen zu spät** (Log: `Stop waiting for response`): `send_wait_time` am
  `modbus:`-Block erhöhen, der Hub bestimmt die Wartezeit (Standard 2000 ms).
- **Sporadische Timeouts**: Terminierung (120 Ω an beiden Enden) und verdrilltes Kabel
  prüfen; bei langen Leitungen Baudrate senken.
- **Exception-Fehler im Log**: Das Register existiert auf der Firmware nicht — den
  betreffenden Sensor aus der Config nehmen.
- Der Router hat auch einen **Modbus-TCP-Server** — wer ihn ohnehin im LAN erreichbar
  hat, kann ihn direkt mit der HA-Modbus-Integration abfragen. Der Mehrwert dieser
  Komponente ist die drahtgebundene RS485-Abfrage ohne Netzwerkverbindung.

## Lizenz

MIT
