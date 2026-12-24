# Bluetti Elite 300 – ESP32-H2 BLE-Testprojekt (VS Code / PlatformIO)

Ein kleines lokales Arduino-C++-Projekt. Die wiederverwendbare Klasse
`BluettiElite300` sucht die Powerstation, öffnet eine BLE-Verbindung,
führt den V2-Handshake aus und fragt Messwerte per Modbus FC3 ab.
Die Testanwendung gibt jede vollständige neue Messung mit `printf()` aus.
Keine Cloud, kein WLAN, kein MQTT, keine Modbus-Schreibbefehle.

## Start

1. Repository klonen und dessen Projektordner in VS Code öffnen.
2. Die Erweiterung **PlatformIO IDE** installieren. Beim ersten Build lädt sie
   das ESP32-SDK und NimBLE-Arduino herunter.
3. ESP32 per USB anschließen, Elite 300 einschalten und Bluetooth aktivieren.
   Die Bluetti-Handy-App vorher schließen bzw. deren BLE-Verbindung trennen.
4. In PlatformIO **Build**, dann **Upload**, dann **Monitor** ausführen.
   UART-Monitor: **115200 Baud**. Auf dem H2-DevKitM-1 den mit
   USB **to UART** gekennzeichneten Anschluss verwenden (UART0/stdout),
   nicht den nativen USB-Serial/JTAG-Anschluss. Gleiches gilt beim S3.
5. Standardboard ist nun das **ESP32-H2-DevKitM-1** (4 MB Flash).
   Falls dein H2-Board abweicht, die passende board-ID setzen.
   Die bisherigen Environments `esp32dev` und `esp32s3` bleiben verfügbar.

### Build-Umgebungen

| Environment | Board | Arduino-Plattform |
|---|---|---|
| esp32h2 (Standard) | esp32-h2-devkitm-1 | pioarduino 55.03.35 / Arduino 3.3.5 |
| esp32dev | esp32dev | espressif32 6.12.0 / Arduino 2.0.17 |
| esp32s3 | esp32-s3-devkitc-1 | espressif32 6.12.0 / Arduino 2.0.17 |

Der H2 nutzt ausschließlich BLE; WLAN ist weder vorhanden noch erforderlich.
NimBLE-Arduino bleibt auf Version 2.3.8 festgelegt. Die Krypto-Klasse
enthält die API-Unterscheidung zwischen mbedTLS 2.x und 3.x bereits.
Die Testanwendung setzt den Arduino-Loop-Stack auf 20 KiB für BLE/ECC.

Alternativ im PlatformIO-Terminal:

```sh
pio run -e esp32h2
pio run -e esp32h2 -t upload
pio device monitor -e esp32h2
```

Geräteauswahl: `BLUETTI_MAC` in src/main.cpp leer lassen, wenn nur eine
Elite 300 sichtbar ist. Bei mehreren Geräten die BLE-MAC-Adresse
(z. B. AA:BB:CC:DD:EE:FF, nicht die Seriennummer) eintragen. Das Projekt
ermittelt zusätzlich den BLE-Adresstyp per Scan.

## BLE-Handshake-Diagnose

Die Testanwendung aktiviert `bluetti.setDebug(true)`, damit Scan, MTU,
GATT-Eigenschaften, V2-Handshake-Typen, Rahmenlängen, Prüfsummen und
Fehlergründe im seriellen Monitor sichtbar sind. Neu sind AES-128-/AES-256-
und ein ECDSA-Selbsttest direkt beim Start. Der bisherige native CBC-Pfad
wird für öffentliche Testvektoren mit 2/6-Byte-Versatz verglichen.
Die eigentliche Kommunikation verwendet CBC-Verkettung über ausgerichtete
einzelne mbedTLS-AES-Blöcke, um mögliche DMA-/Alignment-Probleme des H2
auszuschließen. Bei einem abweichenden Peer-Key-Trailer zeichnet der
Debugmodus nur die öffentliche Challenge und den verschlüsselten
Peer-Key-Handshake auf (KEX capture), keine Sitzungsgeheimnisse. Es werden keine privaten
Schlüssel, AES-Schlüssel oder vollständigen entschlüsselten Nutzdaten
ausgegeben. Bei einem Fehler bitte alle Zeilen mit `[EL300]` ab
`Connected` bis `KEX rejected` bzw. `Error` prüfen.
Mit `bluetti.setDebug(false)` lassen sich die Zusatzmeldungen abschalten.

Bei einer beobachteten EL300-Firmware meldete ein korrekt gerahmter,
verschlüsselter öffentlicher Schlüssel eine abweichende additive Prüfsumme.
Wie in der Community-Referenz bluetti-bt-lib wird dieser Trailer als
Warnung behandelt, allerdings ausschließlich bei verschlüsselten
KEX-Typen 04 (128 Bytes) und 06 (Erfolg nach verifiziertem Peer).
Die ECDSA-Signatur (Peer-Key + Challenge-IV), Modellprüfung,
Modbus-CRC und erwartete Rahmenlängen bleiben zwingend. Auch eine
wiederholte Schlüsselanfrage wird vor erneuter Antwort signaturgeprüft.
Ein fehlerhafter Trailer in der Klartext-Challenge führt weiter zum Abbruch.

## Beispieldaten (nur demonstrativ)

```
[10245 ms] Elite 300 (aa:bb:cc:dd:ee:ff)
SOC:           86 %
AC Eingang:    0 W
DC/PV Eingang: 220 W
AC Ausgang:    95 W (AN)
DC Ausgang:    20 W (AN)
Leistungsbilanz: +105 W
```

DC/PV Eingang umfasst auch andere DC-Quellen; die Bilanz ist die Differenz
Ein-/Ausgangsleistung, nicht die gemessene Batterieleistung (Verluste fehlen).

## Projektstruktur

- platformio.ini: ESP32-H2/ESP32/ESP32-S3, NimBLE 2.3.8, UART-Monitor.
- src/main.cpp: Testanwendung mit printf.
- lib/BluettiElite300/src/BluettiElite300.h und .cpp: BLE-/Krypto-Klasse.
- lib/BluettiElite300/src/BluettiProtocol.h: CRC, Frame- und Antwortprüfung.
- tests/protocol_test.cpp: hardwareunabhängiger C++-Test.

## API

```cpp
BluettiElite300 bluetti;
bluetti.begin("", 3000);       // automatische Suche, 3 s Pause nach jedem Poll
if (bluetti.update()) {
    auto values = bluetti.data();
    printf("SOC: %u %%\n", unsigned(values.soc));
}
// bluetti.fresh() prüft Gültigkeit und Alter.
// bluetti.readRegisters(102, 1, &raw) erlaubt weitere FC3-Leseabfragen,
// nachdem die verschlüsselte Verbindung hergestellt wurde.
// bluetti.end() beendet die Verbindung.
```

Klassenmethoden nur aus einem Arduino-Task aufrufen. Scan, connect() und
Handshake sind blockierend; im einfachen Testprojekt bewusst kein weiterer
FreeRTOS-Worker. Bei einem ungültigen oder fehlenden Modbus-Frame wird die
Verbindung getrennt, der letzte Snapshot als ungültig markiert und nach
4 s erneut versucht. Keine Nullwerte als Ersatz für ausgefallene Messwerte.

| Register | Daten |
|---|---|
| 102 | SOC, % |
| 140 | DC-Ausgang, W |
| 142 | AC-Ausgang, W |
| 144 | DC-/PV-Eingang, W |
| 146 | AC-Eingang, W |
| 2011 | AC-Ausgang an/aus |
| 2012 | DC-Ausgang an/aus |
| 110–115 | Modellkennung (EL300), beim Verbindungsaufbau geprüft |

## Teststatus / Grenzen

- Der Host-Test prüft Modbus-CRC (bekannter Standardvektor), FC3-Request,
  Antwort, beschädigte und unvollständige Antworten, Exception,
  Handshake-Prüfsumme und berechnete AES-Rahmenlängen.
- Der Host-Kryptotest prüft die CBC-Verkettung mit OpenSSL und NIST
  AES-128/AES-256 Referenzvektoren samt ungeraden Wire-Puffer-Offsets.
- Einen vollständigen ESP32-Build konnte ich in dieser Umgebung nicht
  durchführen (PlatformIO/Arduino-Toolchain nicht installiert). Auch
  BLE-Handshake und Register wurden hier nicht an echter Hardware geprüft.
  Dies gilt auch für das neue H2-Environment: noch kein H2-Firmware-Build
  und kein Hardwaretest.
- Das Protokoll basiert auf öffentlich dokumentierten Community-Erkenntnissen,
  keine offizielle ESP32-SDK-Unterstützung. Firmware-Updates können es ändern.
- Bluetooth-Krypto verwendet die für das Geräteprotokoll öffentlich
  dokumentierten gemeinsamen Schlüssel; das ist kein Ersatz für eine
  moderne, individuelle Authentisierung.
- Auf dem ESP32-S2 und anderen Chips ohne BLE funktioniert es nicht.

Host-Test mit g++ (optional):
```sh
g++ -std=c++11 -Wall -Wextra -Werror tests/protocol_test.cpp -o protocol_test
./protocol_test
# Optional, mit libssl-dev / OpenSSL-Entwicklungsbibliothek:
g++ -std=c++11 -Wall -Wextra -Werror tests/crypto_test.cpp -lcrypto -o crypto_test
./crypto_test
```

Quellen:
- Elite-300-spezifische BLE- und Register-Dokumentation:
  https://github.com/iamburny/bluetti-hmi-screen/blob/HEAD/docs/BLUETTI.md
- Community V2-Protokoll / Verschlüsselung (MIT):
  https://github.com/Patrick762/bluetti-bt-lib
- AES-Framing ergänzend:
  https://github.com/j4m3z0r/bluetti-monitor/blob/master/PROTOCOL.md
- NimBLE-Arduino 2.x:
  https://github.com/h2zero/NimBLE-Arduino
- Arduino-3.x-Plattform für ESP32-H2:
  https://github.com/pioarduino/platform-espressif32
- ESP32-H2-DevKitM-1-Anschlüsse:
  https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32h2/esp32-h2-devkitm-1/user_guide.html
