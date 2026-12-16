/*
  OUTAGE LOGGER - TEAM S006 (POWER TRACKERS)
  Arduino Uno prototype

  FUNCTIONS
  - Reads an analogue output from a suitable, isolated voltage-sensing interface.
  - Uses an RTC to timestamp outage start and restoration.
  - Displays status on a 16x2 LCD connected in 4-bit parallel mode.
  - Saves outage records to a MicroSD card as CSV.

  REQUIRED LIBRARIES
  - RTClib by Adafruit
  - LiquidCrystal (normally included with the Arduino IDE)

  BUILT-IN / STANDARD LIBRARIES
  - SPI
  - SD
  - Wire

  IMPORTANT HARDWARE NOTES
  1. This sketch assumes the LCD has NO I2C backpack.
  2. RTC model is not yet identified. The default below is DS3231.
     If the RTC board is marked DS1307, change RTC_TYPE to RTC_DS1307.
  3. The voltage sensor module and its safe interface are not identified.
     A0 must receive a SAFE, conditioned, isolated low-voltage signal only.
     NEVER connect mains voltage directly to Arduino, breadboard, or A0.
  4. VOLTAGE_THRESHOLD is a placeholder. Calibrate it using safe,
     measured sensor output values before relying on outage detection.
  5. Pin assignments below are proposed defaults. Check the actual wiring
     and change the pin constants if your prototype is wired differently.
  6. The backup-power circuit must independently provide a regulated,
     suitable supply to the Arduino and required modules during an outage.

  PROPOSED PIN MAP (Arduino Uno)
  Voltage sensor signal : A0
  RTC SDA               : A4
  RTC SCL               : A5
  MicroSD CS            : D10 (SPI: D11 MOSI, D12 MISO, D13 SCK)
  LCD RS                : D2
  LCD Enable            : D3
  LCD D4, D5, D6, D7    : D4, D5, D6, D7

  CSV columns:
  Event,Outage_Start,Restoration_Time,Duration_Seconds
*/

#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <RTClib.h>
#include <LiquidCrystal.h>

// -------------------- USER CONFIGURATION --------------------

// Select the RTC type after checking the marking on the RTC chip.
// Leave 0 for DS3231. Change to 1 for DS1307.
#define USE_DS1307 0

// Voltage sensor analogue input.
const byte VOLTAGE_SENSOR_PIN = A0;

// IMPORTANT: This is only a starting placeholder, not a calibrated value.
// Read the sensor's safe output with supply present and absent, then set
// a threshold between those readings.
const int VOLTAGE_THRESHOLD = 512;

// Set true if the sensor reading is ABOVE the threshold when supply is present.
// Set false if the sensor reading is BELOW the threshold when supply is present.
const bool SUPPLY_PRESENT_WHEN_ABOVE_THRESHOLD = true;

// Require the new condition to remain stable for this long before changing state.
const unsigned long STATE_DEBOUNCE_MS = 1500;

// MicroSD chip-select pin.
const byte SD_CS_PIN = 10;

// LCD pins for a standard parallel 16x2 LCD (4-bit mode).
const byte LCD_RS = 2;
const byte LCD_EN = 3;
const byte LCD_D4 = 4;
const byte LCD_D5 = 5;
const byte LCD_D6 = 6;
const byte LCD_D7 = 7;

// CSV file on the MicroSD card.
const char LOG_FILE_NAME[] = "OUTAGES.CSV";

// -------------------- HARDWARE OBJECTS --------------------

#if USE_DS1307
RTC_DS1307 rtc;
#else
RTC_DS3231 rtc;
#endif

LiquidCrystal lcd(LCD_RS, LCD_EN, LCD_D4, LCD_D5, LCD_D6, LCD_D7);

// -------------------- SYSTEM VARIABLES --------------------

bool rtcReady = false;
bool sdReady = false;

bool confirmedSupplyPresent = false;
bool candidateSupplyPresent = false;
unsigned long candidateSince = 0;

bool outageOpen = false;
DateTime outageStart;

unsigned long lastDisplayUpdate = 0;
const unsigned long DISPLAY_UPDATE_MS = 500;

// -------------------- HELPER FUNCTIONS --------------------

bool readSupplyPresent() {
  int sensorValue = analogRead(VOLTAGE_SENSOR_PIN);

  if (SUPPLY_PRESENT_WHEN_ABOVE_THRESHOLD) {
    return sensorValue > VOLTAGE_THRESHOLD;
  } else {
    return sensorValue < VOLTAGE_THRESHOLD;
  }
}

void printTwoDigits(File &file, int value) {
  if (value < 10) file.print('0');
  file.print(value);
}

void printDateTimeToFile(File &file, const DateTime &dt) {
  file.print(dt.year());
  file.print('-');
  printTwoDigits(file, dt.month());
  file.print('-');
  printTwoDigits(file, dt.day());
  file.print(' ');
  printTwoDigits(file, dt.hour());
  file.print(':');
  printTwoDigits(file, dt.minute());
  file.print(':');
  printTwoDigits(file, dt.second());
}

void printDateTimeToLcd(const DateTime &dt) {
  printTwoDigitsLcd(dt.hour());
  lcd.print(':');
  printTwoDigitsLcd(dt.minute());
  lcd.print(':');
  printTwoDigitsLcd(dt.second());
}

void printTwoDigitsLcd(int value) {
  if (value < 10) lcd.print('0');
  lcd.print(value);
}

void createLogFileIfNeeded() {
  if (!sdReady) return;

  if (!SD.exists(LOG_FILE_NAME)) {
    File file = SD.open(LOG_FILE_NAME, FILE_WRITE);
    if (file) {
      file.println(F("Event,Outage_Start,Restoration_Time,Duration_Seconds"));
      file.close();
    } else {
      sdReady = false;
    }
  }
}

void recordOutageStart(const DateTime &startTime) {
  outageStart = startTime;
  outageOpen = true;

  // A start event is also written immediately, so it is not lost
  // merely because restoration has not happened yet.
  if (sdReady) {
    File file = SD.open(LOG_FILE_NAME, FILE_WRITE);
    if (file) {
      file.print(F("OUTAGE_STARTED,"));
      printDateTimeToFile(file, outageStart);
      file.println(F(",,"));
      file.close();
    } else {
      sdReady = false;
    }
  }
}

void recordRestoration(const DateTime &restoreTime) {
  if (!outageOpen) return;

  uint32_t durationSeconds = restoreTime.unixtime() - outageStart.unixtime();

  if (sdReady) {
    File file = SD.open(LOG_FILE_NAME, FILE_WRITE);
    if (file) {
      file.print(F("OUTAGE_COMPLETED,"));
      printDateTimeToFile(file, outageStart);
      file.print(',');
      printDateTimeToFile(file, restoreTime);
      file.print(',');
      file.println(durationSeconds);
      file.close();
    } else {
      sdReady = false;
    }
  }

  outageOpen = false;
}

void showStatus() {
  lcd.clear();

  if (!rtcReady) {
    lcd.setCursor(0, 0);
    lcd.print(F("RTC NOT READY"));
  } else if (outageOpen) {
    lcd.setCursor(0, 0);
    lcd.print(F("POWER OUTAGE"));
    lcd.setCursor(0, 1);
    lcd.print(F("Since "));
    printTwoDigitsLcd(outageStart.hour());
    lcd.print(':');
    printTwoDigitsLcd(outageStart.minute());
  } else {
    lcd.setCursor(0, 0);
    lcd.print(F("SUPPLY AVAILABLE"));
    lcd.setCursor(0, 1);
    lcd.print(F("Time "));
    printDateTimeToLcd(rtc.now());
  }

  if (!sdReady) {
    // Keep the main status visible; SD state is reported in Serial Monitor.
  }
}

void updateSupplyState() {
  bool currentReading = readSupplyPresent();

  if (currentReading != candidateSupplyPresent) {
    candidateSupplyPresent = currentReading;
    candidateSince = millis();
  }

  if (candidateSupplyPresent != confirmedSupplyPresent &&
      millis() - candidateSince >= STATE_DEBOUNCE_MS) {

    confirmedSupplyPresent = candidateSupplyPresent;

    if (!rtcReady) {
      Serial.println(F("Supply state changed, but RTC is unavailable; timestamp not recorded."));
      return;
    }

    DateTime eventTime = rtc.now();

    if (!confirmedSupplyPresent) {
      Serial.println(F("Electricity supply interruption detected."));
      recordOutageStart(eventTime);
    } else {
      Serial.println(F("Electricity supply restored."));
      recordRestoration(eventTime);
    }

    showStatus();
  }
}

// -------------------- SETUP --------------------

void setup() {
  Serial.begin(9600);
  pinMode(VOLTAGE_SENSOR_PIN, INPUT);

  lcd.begin(16, 2);
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("OUTAGE LOGGER"));
  lcd.setCursor(0, 1);
  lcd.print(F("Starting..."));

  Wire.begin();

  // Start RTC.
  if (rtc.begin()) {
    rtcReady = true;
    Serial.println(F("RTC detected."));

    // If the RTC lost power, set it to the sketch compilation time.
    // Upload the sketch after checking the computer's date/time.
    if (rtc.lostPower()) {
      rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
      Serial.println(F("RTC time set to sketch compilation time."));
    }
  } else {
    rtcReady = false;
    Serial.println(F("RTC not detected. Check model, wiring and library."));
  }

  // Start MicroSD.
  if (SD.begin(SD_CS_PIN)) {
    sdReady = true;
    Serial.println(F("MicroSD card initialized."));
    createLogFileIfNeeded();
  } else {
    sdReady = false;
    Serial.println(F("MicroSD initialization failed. Check card and wiring."));
  }

  // Establish initial sensor state. This is a starting state only;
  // an outage already in progress at power-up is not automatically
  // assigned a start time because its actual start time is unknown.
  confirmedSupplyPresent = readSupplyPresent();
  candidateSupplyPresent = confirmedSupplyPresent;
  candidateSince = millis();

  showStatus();

  Serial.println(F("Outage Logger ready."));
  Serial.println(F("Open Serial Monitor at 9600 baud for diagnostics."));
}

// -------------------- MAIN LOOP --------------------

void loop() {
  updateSupplyState();

  if (millis() - lastDisplayUpdate >= DISPLAY_UPDATE_MS) {
    lastDisplayUpdate = millis();

    if (rtcReady) {
      showStatus();
    }
  }
}
