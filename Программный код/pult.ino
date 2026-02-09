#include <SPI.h>
#include <nRF24L01.h>
#include <RF24.h>
#include <Wire.h> 
#include <LiquidCrystal_I2C.h>

#define CE_PIN 9
#define CSN_PIN 10 
#define BTN_SEND 2
#define ENCODER_S1 6
#define ENCODER_S2 4
#define ENCODER_KEY 5

// Команды
#define CMD_FULL_SHOW 1
#define CMD_EMERGENCY_STOP 99
#define CMD_GET_ANGLE_H 10  // Запросить угол горизонтального серво
#define CMD_GET_ANGLE_V 11  // Запросить угол вертикального серво

// Ответы
#define RESP_ANGLE_H 20     // Ответ: угол горизонтального серво
#define RESP_ANGLE_V 21     // Ответ: угол вертикального серво

RF24 radio(CE_PIN, CSN_PIN);
const byte address[6] = "00001";
LiquidCrystal_I2C lcd(0x27, 16, 2);

// Состояния
enum State {
  STATE_MENU,
  STATE_SHOW_RUNNING,
  STATE_EMERGENCY_STOP
};

State currentState = STATE_MENU;

// Переменные
int menuCounter = 1;
bool lastClk;
bool btnSendPressed = false;
unsigned long sendTime = 0;
unsigned long keyPressStartTime = 0;
bool keyIsPressed = false;
const unsigned long HOLD_TIME_FOR_STOP = 1000; // Удержание 1 сек
const unsigned long RESPONSE_TIMEOUT = 15000;

// Текущие углы серво
int currentAngleH = 90;
int currentAngleV = 90;

// Меню
const char* menuItems[] = {
  "LASER           ",
  "SERVO 1 (H)     ",
  "SERVO 2 (V)     ",
  "MICROCONTROLLER "
};

void setup() {
  pinMode(BTN_SEND, INPUT_PULLUP);
  pinMode(ENCODER_S1, INPUT_PULLUP);
  pinMode(ENCODER_S2, INPUT_PULLUP);
  pinMode(ENCODER_KEY, INPUT_PULLUP);

  Serial.begin(9600);
  Serial.println("Pult Remote v3.0 with Emergency Stop and Angle Display");

  lcd.init();
  lcd.backlight();
  lcd.clear();

  if (!radio.begin()) {
    lcd.setCursor(0, 0);
    lcd.print("Radio FAIL!");
    while (1);
  }

  radio.openWritingPipe(address);
  radio.openReadingPipe(1, address);
  radio.setPALevel(RF24_PA_MAX);
  radio.setDataRate(RF24_1MBPS);
  radio.setChannel(76);
  radio.stopListening();

  lastClk = digitalRead(ENCODER_S1);
  updateDisplay();
}

void updateDisplay() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("ADR:00001 MODE:");
  lcd.setCursor(0, 1);
  lcd.print(">");
  lcd.print(menuItems[menuCounter - 1]);
}

void updateShowDisplay(const char* line1, const char* line2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line1);
  lcd.setCursor(0, 1);
  lcd.print(line2);
}

bool sendCommand(int cmd) {
  radio.stopListening();
  bool success = radio.write(&cmd, sizeof(cmd));
  radio.startListening();
  return success;
}

void sendEmergencyStop() {
  Serial.println("SENDING EMERGENCY STOP COMMAND...");

  for (int i = 0; i < 3; i++) {
    radio.stopListening();
    int cmd = CMD_EMERGENCY_STOP;
    bool sent = radio.write(&cmd, sizeof(cmd));
    Serial.print("Stop command attempt ");
    Serial.print(i + 1);
    Serial.print(": ");
    Serial.println(sent ? "OK" : "FAILED");
    delay(10);
  }
  radio.startListening();
}

void handleEncoder() {
  bool currentClk = digitalRead(ENCODER_S1);

  if (currentClk != lastClk && currentClk == LOW) {
    if (currentState == STATE_MENU) {
      if (digitalRead(ENCODER_S2) != currentClk) {
        menuCounter++;
        if (menuCounter > 4) menuCounter = 1;
      } else {
        menuCounter--;
        if (menuCounter < 1) menuCounter = 4;
      }
      updateDisplay();
    }
  }
  lastClk = currentClk;
}

void handleButtons() {
  // Кнопка отправки (красная)
  bool sendBtnState = digitalRead(BTN_SEND) == LOW;
  if (sendBtnState && !btnSendPressed) {
    btnSendPressed = true;

    if (currentState == STATE_MENU) {
      int cmdToSend = menuCounter;

      if (cmdToSend == 1) { // Запуск полного шоу
        if (sendCommand(CMD_FULL_SHOW)) {
          currentState = STATE_SHOW_RUNNING;
          sendTime = millis();
          updateShowDisplay("RUN 00001: SCAN", "STOP:Hold Key 1s");
          Serial.println("Full show started");
        }
      } else { // Отправка одиночной команды
        if (sendCommand(cmdToSend)) {
          updateShowDisplay("Command sent", menuItems[menuCounter - 1]);
          delay(1000);
          updateDisplay();
        }
      }
    }
  }

  if (!sendBtnState) {
    btnSendPressed = false;
  }

  // Обработка кнопки энкодера для экстренной остановки
  bool encoderBtnState = digitalRead(ENCODER_KEY) == LOW;

  if (encoderBtnState && !keyIsPressed) {
    keyIsPressed = true;
    keyPressStartTime = millis();
    Serial.println("Encoder key pressed (start counting)");
  }

  if (!encoderBtnState && keyIsPressed) {
    keyIsPressed = false;
    unsigned long pressDuration = millis() - keyPressStartTime;

    if (pressDuration >= HOLD_TIME_FOR_STOP && currentState == STATE_SHOW_RUNNING) {
      currentState = STATE_EMERGENCY_STOP;
      sendEmergencyStop();

      updateShowDisplay("EMERGENCY STOP!", "Signal sent");
      Serial.println("Emergency stop activated!");

      delay(2000);
      currentState = STATE_MENU;
      updateDisplay();
    }
  }

  // Отображение обратного отсчёта во время удержания
  if (keyIsPressed && currentState == STATE_SHOW_RUNNING) {
    unsigned long holdTime = millis() - keyPressStartTime;

    if (holdTime < HOLD_TIME_FOR_STOP) {
      int remaining = (HOLD_TIME_FOR_STOP - holdTime) / 100;
      if (remaining <= 10) {
        char line2[17];
        snprintf(line2, 17, "STOP: %d sec...", remaining / 10);
        lcd.setCursor(0, 1);
        lcd.print(line2);
      }
    } else if (holdTime >= HOLD_TIME_FOR_STOP) {
      lcd.setCursor(0, 1);
      lcd.print("RELEASE TO STOP!");
    }
  }
}

void handleResponses() {
  if (currentState == STATE_SHOW_RUNNING && radio.available()) {
    int response = 0;
    radio.read(&response, sizeof);