#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <math.h>

#include <SSD1306Wire.h>
#include <Adafruit_BMP085.h>
#include <lmic.h>
#include <hal/hal.h>

#include "secrets.h"

static SSD1306Wire display(0x3C, SDA, SCL);
static Adafruit_BMP085 bmp;

static constexpr unsigned long DISPLAY_REFRESH_MS = 2000UL;
static constexpr unsigned DEFAULT_TX_INTERVAL_SECONDS = 300U; // 5 min (TTN fair-use friendly)
static constexpr unsigned MIN_TX_INTERVAL_SECONDS = 30U;      // 30s (TTN fair-use minimum)
static constexpr unsigned MAX_TX_INTERVAL_SECONDS = 3600U;    // 1h (arbitrary)
static constexpr uint8_t UPLINK_PORT = 1;
static constexpr int32_t SEA_LEVEL_PRESSURE_PA = 101325;

static osjob_t sendjob;
static unsigned long lastDisplayRefreshMs = 0;
static unsigned txIntervalSeconds = DEFAULT_TX_INTERVAL_SECONDS;

struct SensorValues
{
    float temperatureC;
    float pressureHpa;
    float altitudeM;
    bool valid;
};

static SensorValues latestValues = {0.0f, 0.0f, 0.0f, false};

static uint8_t payloadBuffer[8] = {0};
static size_t payloadLength = 0;

static char statusLine1[24] = "BOOT";
static char statusLine2[24] = "Init";

const lmic_pinmap lmic_pins = {
    .nss = 18,
    .rxtx = LMIC_UNUSED_PIN,
    .rst = 23,
    .dio = {26, 33, 32},
};

static void copyAndReverseEui(u1_t *dst, const u1_t *src, size_t len)
{
    memcpy_P(dst, src, len);
    for (size_t i = 0; i < len / 2; ++i)
    {
        const u1_t tmp = dst[i];
        dst[i] = dst[len - 1 - i];
        dst[len - 1 - i] = tmp;
    }
}

void os_getArtEui(u1_t *buf) { copyAndReverseEui(buf, JOIN_EUI, 8); }
void os_getDevEui(u1_t *buf) { copyAndReverseEui(buf, DEV_EUI, 8); }
void os_getDevKey(u1_t *buf) { memcpy_P(buf, APP_KEY, 16); }

static bool keysConfigured()
{
    bool devSet = false;
    bool appSet = false;

    for (uint8_t b : DEV_EUI)
    {
        if (b != 0x00)
        {
            devSet = true;
            break;
        }
    }
    for (uint8_t b : APP_KEY)
    {
        if (b != 0x00)
        {
            appSet = true;
            break;
        }
    }
    return devSet && appSet;
}

static void printHexProgmem(const char *label, const u1_t *src, size_t len)
{
    uint8_t buf[16] = {0};
    if (len > sizeof(buf))
    {
        len = sizeof(buf);
    }

    memcpy_P(buf, src, len);
    Serial.print(label);
    Serial.print(": ");
    for (size_t i = 0; i < len; ++i)
    {
        if (buf[i] < 0x10)
        {
            Serial.print('0');
        }
        Serial.print(buf[i], HEX);
        if (i + 1 < len)
        {
            Serial.print(' ');
        }
    }
    Serial.println();
}

static bool allZeroProgmem(const u1_t *src, size_t len)
{
    uint8_t b = 0;
    for (size_t i = 0; i < len; ++i)
    {
        memcpy_P(&b, src + i, 1);
        if (b != 0x00)
        {
            return false;
        }
    }
    return true;
}

static void printLoraConfigSummary()
{
    Serial.println("LoRaWAN config:");
    printHexProgmem("  JOIN_EUI(MSB)", JOIN_EUI, 8);
    printHexProgmem("  DEV_EUI(MSB)", DEV_EUI, 8);
    printHexProgmem("  APP_KEY(MSB)", APP_KEY, 16);
    Serial.print("  Region macro: ");
#if defined(CFG_eu868)
    Serial.println("CFG_eu868");
#elif defined(CFG_us915)
    Serial.println("CFG_us915");
#elif defined(CFG_au915)
    Serial.println("CFG_au915");
#elif defined(CFG_as923)
    Serial.println("CFG_as923");
#elif defined(CFG_kr920)
    Serial.println("CFG_kr920");
#elif defined(CFG_in866)
    Serial.println("CFG_in866");
#else
    Serial.println("UNKNOWN");
#endif
    Serial.println("  LoRa pins: NSS=18 RST=23 DIO0=26 DIO1=33 DIO2=32");
    if (allZeroProgmem(JOIN_EUI, 8))
    {
        Serial.println("  WARN: JOIN_EUI ist 00..00 (nur korrekt, wenn in TTN exakt gleich gesetzt)");
    }
}

static SensorValues readSensor()
{
    SensorValues values{};
    values.temperatureC = bmp.readTemperature();
    values.pressureHpa = bmp.readPressure() / 100.0f;
    values.altitudeM = bmp.readAltitude(SEA_LEVEL_PRESSURE_PA);

    values.valid = !isnan(values.temperatureC) && !isnan(values.pressureHpa) && !isnan(values.altitudeM);
    return values;
}

static size_t encodePayload(const SensorValues &values, uint8_t *out, size_t outMaxLen)
{
    if (out == nullptr || outMaxLen < 6 || !values.valid)
    {
        return 0;
    }

    const int16_t temperatureX100 = static_cast<int16_t>(lroundf(values.temperatureC * 100.0f));
    const uint16_t pressureX10 = static_cast<uint16_t>(lroundf(values.pressureHpa * 10.0f));
    const int16_t altitudeX10 = static_cast<int16_t>(lroundf(values.altitudeM * 10.0f));

    out[0] = highByte(temperatureX100);
    out[1] = lowByte(temperatureX100);
    out[2] = highByte(pressureX10);
    out[3] = lowByte(pressureX10);
    out[4] = highByte(altitudeX10);
    out[5] = lowByte(altitudeX10);

    return 6;
}

static void updateStatus(const char *line1, const char *line2)
{
    snprintf(statusLine1, sizeof(statusLine1), "%s", line1 != nullptr ? line1 : "");
    snprintf(statusLine2, sizeof(statusLine2), "%s", line2 != nullptr ? line2 : "");

    Serial.println(statusLine1);
    Serial.println(statusLine2);
}

static void logEvent(const char *name, ev_t ev)
{
    Serial.print("LMIC Event: ");
    Serial.print(name);
    Serial.print(" (");
    Serial.print(static_cast<int>(ev));
    Serial.println(")");
}

static void logTxParams()
{
    Serial.print("  TX freq: ");
    Serial.print(static_cast<float>(LMIC.freq) / 1000000.0f, 3);
    Serial.print(" MHz");
    Serial.print("  DR=");
    Serial.print(static_cast<int>(LMIC.datarate));
    Serial.print("  TXP=");
    Serial.println(static_cast<int>(LMIC.txpow));
}

static void drawScreen()
{
    display.clear();
    display.setTextAlignment(TEXT_ALIGN_LEFT);
    display.setFont(ArialMT_Plain_10);

    if (latestValues.valid)
    {
        char line[32];

        snprintf(line, sizeof(line), "Temp: %.1f C", latestValues.temperatureC);
        display.drawString(0, 0, line);

        snprintf(line, sizeof(line), "Druck: %.1f hPa", latestValues.pressureHpa);
        display.drawString(0, 12, line);

        snprintf(line, sizeof(line), "Hoehe: %.1f m", latestValues.altitudeM);
        display.drawString(0, 24, line);
    }
    else
    {
        display.drawString(0, 0, "Sensor: keine Daten");
    }

    display.drawString(0, 42, statusLine1);
    display.drawString(0, 54, statusLine2);
    display.display();
}

static void do_send(osjob_t *)
{
    if (LMIC.opmode & OP_TXRXPEND)
    {
        updateStatus("TX pending", "warte");
        return;
    }

    latestValues = readSensor();
    payloadLength = encodePayload(latestValues, payloadBuffer, sizeof(payloadBuffer));
    if (payloadLength == 0)
    {
        updateStatus("Sensorfehler", "kein Uplink");
        return;
    }

    LMIC_setTxData2(UPLINK_PORT, payloadBuffer, payloadLength, 0);
    char line[24];
    snprintf(line, sizeof(line), "Port1 6B %us", txIntervalSeconds);
    updateStatus("Uplink queued", line);
}

static void handleDownlink()
{
    if (LMIC.dataLen == 0)
    {
        return;
    }

    const uint8_t *data = LMIC.frame + LMIC.dataBeg;
    const uint8_t cmd = data[0];

    if (cmd == 0x01 && LMIC.dataLen >= 3)
    {
        const unsigned newInterval = (static_cast<unsigned>(data[1]) << 8) | static_cast<unsigned>(data[2]);
        if (newInterval >= MIN_TX_INTERVAL_SECONDS && newInterval <= MAX_TX_INTERVAL_SECONDS)
        {
            txIntervalSeconds = newInterval;
            char line[24];
            snprintf(line, sizeof(line), "Intervall %us", txIntervalSeconds);
            updateStatus("Downlink OK", line);
        }
        else
        {
            updateStatus("Downlink Fehler", "Intervall ungueltig");
        }
        return;
    }

    updateStatus("Downlink unbek.", "Cmd nicht erkannt");
}

void onEvent(ev_t ev)
{
    switch (ev)
    {
    case EV_SCAN_TIMEOUT:
        logEvent("EV_SCAN_TIMEOUT", ev);
        break;
    case EV_BEACON_FOUND:
        logEvent("EV_BEACON_FOUND", ev);
        break;
    case EV_BEACON_MISSED:
        logEvent("EV_BEACON_MISSED", ev);
        break;
    case EV_BEACON_TRACKED:
        logEvent("EV_BEACON_TRACKED", ev);
        break;
    case EV_JOINING:
        logEvent("EV_JOINING", ev);
        updateStatus("EV_JOINING", "warte Join");
        break;
    case EV_JOINED:
        logEvent("EV_JOINED", ev);
        updateStatus("EV_JOINED", "TTN verbunden");
        break;
    case EV_JOIN_FAILED:
        logEvent("EV_JOIN_FAILED", ev);
        updateStatus("EV_JOIN_FAILED", "retry 60s");
        os_setTimedCallback(&sendjob, os_getTime() + sec2osticks(60), do_send);
        break;
    case EV_REJOIN_FAILED:
        logEvent("EV_REJOIN_FAILED", ev);
        updateStatus("EV_REJOIN_FAILED", "retry 60s");
        os_setTimedCallback(&sendjob, os_getTime() + sec2osticks(60), do_send);
        break;
    case EV_TXSTART:
        logEvent("EV_TXSTART", ev);
        logTxParams();
        updateStatus("EV_TXSTART", "Sende Join/Uplink");
        break;
    case EV_JOIN_TXCOMPLETE:
        logEvent("EV_JOIN_TXCOMPLETE", ev);
        updateStatus("JOIN ohne Accept", "kein RX1/RX2");
        break;
    case EV_TXCOMPLETE:
        logEvent("EV_TXCOMPLETE", ev);
        if (LMIC.dataLen > 0)
        {
            char dlMessage[24];
            snprintf(dlMessage, sizeof(dlMessage), "Downlink: %u Byte", LMIC.dataLen);
            updateStatus("EV_TXCOMPLETE", dlMessage);
            handleDownlink();
        }
        else
        {
            updateStatus("EV_TXCOMPLETE", "gesendet");
        }
        Serial.print("Naechster Uplink in ");
        Serial.print(txIntervalSeconds);
        Serial.println(" s");
        os_setTimedCallback(&sendjob, os_getTime() + sec2osticks(txIntervalSeconds), do_send);
        break;
    default:
        logEvent("UNHANDLED", ev);
        break;
    }
}

void setup()
{
    Serial.begin(115200);
    delay(200);

    Wire.begin();

    display.init();
    display.flipScreenVertically();
    updateStatus("BOOT", "Init...");
    drawScreen();

    if (!bmp.begin())
    {
        updateStatus("BMP180 Fehler", "stop");
        drawScreen();
        while (true)
        {
            delay(1000);
        }
    }

    if (!keysConfigured())
    {
        updateStatus("Keys fehlen", "include/secrets.h");
        drawScreen();
        while (true)
        {
            delay(1000);
        }
    }

    printLoraConfigSummary();

    latestValues = readSensor();
    drawScreen();

    SPI.begin(5, 19, 27, 18);
    os_init();
    LMIC_reset();
    LMIC_setClockError(MAX_CLOCK_ERROR * 10 / 100);
    LMIC_setLinkCheckMode(0);
    LMIC_setAdrMode(0);
    LMIC_setDrTxpow(DR_SF12, 14);
    LMIC.dn2Dr = DR_SF9;

    updateStatus("JOINING", "starte OTAA");
    drawScreen();
    do_send(&sendjob);
}

void loop()
{
    os_runloop_once();

    const unsigned long now = millis();
    if (now - lastDisplayRefreshMs >= DISPLAY_REFRESH_MS)
    {
        lastDisplayRefreshMs = now;
        latestValues = readSensor();
        drawScreen();
    }
}
