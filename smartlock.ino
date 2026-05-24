#include <SPI.h>
#include <MFRC522.h>
#include <Keypad.h>
#include <LiquidCrystal.h>
#include <Servo.h>

#include <FreeRTOS.h>
#include <task.h>
#include <queue.h>

// ======================================================
// RFID
// ======================================================

#define SS_PIN   PA4
#define RST_PIN  PB1

MFRC522 mfrc522(SS_PIN, RST_PIN);

// ======================================================
// LCD
// ======================================================

LiquidCrystal lcd(PB9, PB10, PA2, PA1, PA0, PB8);

#define LCD_LIGHT_PIN PB15

// ======================================================
// SERVO
// ======================================================

#define SERVO_PIN PA8

Servo doorServo;

// ======================================================
// BUZZER + LED
// ======================================================

#define BUZZER_PIN PA12
#define LED_PIN    PB0

// ======================================================
// KEYPAD
// ======================================================

const byte ROWS = 4;
const byte COLS = 3;

char keys[ROWS][COLS] = {
  {'1','2','3'},
  {'4','5','6'},
  {'7','8','9'},
  {'*','0','#'}
};

byte rowPins[ROWS] = {PB3, PB4, PB5, PB6};
byte colPins[COLS] = {PB12, PB13, PB14};

Keypad keypad = Keypad(
  makeKeymap(keys),
  rowPins,
  colPins,
  ROWS,
  COLS
);

// ======================================================
// QUEUE
// ======================================================

QueueHandle_t keypadQueue;
QueueHandle_t rfidQueue;
QueueHandle_t lcdQueue;
QueueHandle_t doorQueue;

// ======================================================
// STRUCT
// ======================================================

struct LCDMessage
{
  char line1[17];
  char line2[17];
};

struct RFIDMessage
{
  char uid[20];
};

// ======================================================
// MODE
// ======================================================

enum Mode
{
  MODE_NORMAL,
  MODE_MENU,
  MODE_WAIT_ADD,
  MODE_WAIT_RETURN,
  MODE_CHANGE_OLD,
  MODE_CHANGE_NEW
};

Mode mode = MODE_NORMAL;

// ======================================================
// DATA
// ======================================================

String master_code = "775533";

String master_rfid = "31CDA916";

String savedCards[10];

int cardCount = 0;

String input_code = "";
String old_code = "";
String new_code = "";

int wrong_attempts = 0;

char prevKey = 0;

// ======================================================
// TIMEOUT
// ======================================================

unsigned long modeStart = 0;

const unsigned long MODE_TIMEOUT = 30000;

// ======================================================
// LCD SLEEP
// ======================================================

unsigned long lastActivityTime = 0;

bool lcdSleeping = false;

const unsigned long LCD_SLEEP_TIMEOUT = 30000;

// ======================================================
// LCD FUNCTION
// ======================================================

void sendLCD(const char* l1,
             const char* l2)
{
  lastActivityTime = millis();

  if (lcdSleeping)
  {
    digitalWrite(LCD_LIGHT_PIN, HIGH);

    lcd.display();

    lcdSleeping = false;
  }

  LCDMessage msg;

  strncpy(msg.line1, l1, 16);
  strncpy(msg.line2, l2, 16);

  msg.line1[16] = '\0';
  msg.line2[16] = '\0';

  xQueueSend(
    lcdQueue,
    &msg,
    portMAX_DELAY
  );
}

// ======================================================
// WAKE LCD
// ======================================================

void wakeLCD()
{
  lastActivityTime = millis();

  if (lcdSleeping)
  {
    digitalWrite(LCD_LIGHT_PIN, HIGH);

    lcd.display();

    lcdSleeping = false;
  }
}

// ======================================================
// SLEEP LCD
// ======================================================

void sleepLCD()
{
  lcd.noDisplay();

  digitalWrite(LCD_LIGHT_PIN, LOW);

  lcdSleeping = true;
}

// ======================================================
// BEEP
// ======================================================

void beep(int duration)
{
  digitalWrite(BUZZER_PIN, HIGH);

  vTaskDelay(duration / portTICK_PERIOD_MS);

  digitalWrite(BUZZER_PIN, LOW);
}

// ======================================================
// RESET LCD
// ======================================================

void resetLCD()
{
  sendLCD(
    "Moi quet the",
    "Hoac nhap ma:"
  );
}

// ======================================================
// SHOW STARS
// ======================================================

void showStars(int len)
{
  String stars = "";

  for (int i = 0; i < len; i++)
  {
    stars += "*";
  }

  sendLCD(
    "Nhap ma:",
    stars.c_str()
  );
}

// ======================================================
// ADD CARD
// ======================================================

bool addCard(String uid)
{
  for (int i = 0; i < cardCount; i++)
  {
    if (savedCards[i] == uid)
    {
      return false;
    }
  }

  if (cardCount < 10)
  {
    savedCards[cardCount] = uid;

    cardCount++;

    return true;
  }

  return false;
}

// ======================================================
// DELETE ALL CARDS
// ======================================================

void deleteAllCards()
{
  for (int i = 0; i < 10; i++)
  {
    savedCards[i] = "";
  }

  cardCount = 0;
}

// ======================================================
// CHECK TIMEOUT
// ======================================================

void checkTimeout()
{
  if (mode != MODE_NORMAL)
  {
    if (millis() - modeStart > MODE_TIMEOUT)
    {
      mode = MODE_NORMAL;

      input_code = "";

      old_code = "";
      new_code = "";

      prevKey = 0;

      resetLCD();
    }
  }
}

// ======================================================
// TASK LCD
// ======================================================

void TaskLCD(void *pvParameters)
{
  LCDMessage msg;

  while (1)
  {
    if (xQueueReceive(
          lcdQueue,
          &msg,
          portMAX_DELAY))
    {
      lcd.setCursor(0, 0);
      lcd.print("                ");

      lcd.setCursor(0, 0);
      lcd.print(msg.line1);

      lcd.setCursor(0, 1);
      lcd.print("                ");

      lcd.setCursor(0, 1);
      lcd.print(msg.line2);
    }
  }
}

// ======================================================
// TASK KEYPAD
// ======================================================

void TaskKeypad(void *pvParameters)
{
  char key;

  while (1)
  {
    key = keypad.getKey();

    if (key)
    {
      wakeLCD();

      beep(30);

      xQueueSend(
        keypadQueue,
        &key,
        portMAX_DELAY
      );
    }

    vTaskDelay(
      20 / portTICK_PERIOD_MS
    );
  }
}

// ======================================================
// TASK RFID
// ======================================================

void TaskRFID(void *pvParameters)
{
  RFIDMessage msg;

  while (1)
  {
    if (mfrc522.PICC_IsNewCardPresent() &&
        mfrc522.PICC_ReadCardSerial())
    {
      wakeLCD();

      String uid = "";

      for (byte i = 0;
           i < mfrc522.uid.size;
           i++)
      {
        uid += String(
          mfrc522.uid.uidByte[i] < 0x10 ?
          "0" : ""
        );

        uid += String(
          mfrc522.uid.uidByte[i],
          HEX
        );
      }

      uid.toUpperCase();

      uid.toCharArray(msg.uid, 20);

      xQueueSend(
        rfidQueue,
        &msg,
        portMAX_DELAY
      );

      mfrc522.PICC_HaltA();
    }

    vTaskDelay(
      50 / portTICK_PERIOD_MS
    );
  }
}

// ======================================================
// TASK DOOR
// ======================================================

void TaskDoor(void *pvParameters)
{
  int cmd;

  while (1)
  {
    if (xQueueReceive(
          doorQueue,
          &cmd,
          portMAX_DELAY))
    {
      digitalWrite(LED_PIN, HIGH);

      beep(500);

      doorServo.write(90);

      vTaskDelay(
        3000 /
        portTICK_PERIOD_MS
      );

      doorServo.write(0);

      digitalWrite(LED_PIN, LOW);

      vTaskDelay(
        1000 /
        portTICK_PERIOD_MS
      );

      resetLCD();
    }
  }
}

// ======================================================
// TASK CONTROL
// ======================================================

void TaskControl(void *pvParameters)
{
  char key;

  RFIDMessage rfidMsg;

  resetLCD();

  while (1)
  {
    checkTimeout();

    // ==================================================
    // LCD SLEEP
    // ==================================================

    if ((millis() - lastActivityTime >
         LCD_SLEEP_TIMEOUT) &&
         !lcdSleeping)
    {
      sleepLCD();
    }

    // ==================================================
    // KEYPAD
    // ==================================================

    if (xQueueReceive(
          keypadQueue,
          &key,
          10))
    {
      modeStart = millis();

      // ================================================
      // MODE NORMAL
      // ================================================

      if (mode == MODE_NORMAL)
      {
        if (key == '#')
        {
          if (input_code.indexOf(master_code)
              != -1)
          {
            sendLCD(
              "Mat khau dung",
              "Dang mo cua"
            );

            int cmd = 1;

            xQueueSend(
              doorQueue,
              &cmd,
              portMAX_DELAY
            );

            wrong_attempts = 0;
          }
          else
          {
            sendLCD(
              "Sai mat khau",
              ""
            );

            wrong_attempts++;

            for (int i = 0;
                 i < 3;
                 i++)
            {
              beep(150);

              vTaskDelay(
                150 /
                portTICK_PERIOD_MS
              );
            }

            if (wrong_attempts >= 3)
            {
              sendLCD(
                "CANH BAO !!!",
                "Nhap sai"
              );

              for (int i = 0;
                   i < 10;
                   i++)
              {
                beep(250);

                vTaskDelay(
                  250 /
                  portTICK_PERIOD_MS
                );
              }

              wrong_attempts = 0;
            }

            resetLCD();
          }

          input_code = "";
        }
        else
        {
          input_code += key;

          showStars(
            input_code.length()
          );

          // ============================================
          // MENU
          // ============================================

          if (input_code == "0000")
          {
            input_code = "";

            prevKey = 0;

            mode = MODE_MENU;

            sendLCD(
              "00:XOA 01:THEM",
              "5:Thoat"
            );
          }

          // ============================================
          // DOI MK
          // ============================================

          if (input_code == "1111")
          {
            input_code = "";

            old_code = "";
            new_code = "";

            mode =
            MODE_CHANGE_OLD;

            sendLCD(
              "Nhap MK cu",
              ""
            );
          }
        }
      }

      // ================================================
      // MODE MENU
      // ================================================

      else if (mode == MODE_MENU)
      {
        // ===== THEM THE =====

        if (prevKey == '0' &&
            key == '1')
        {
          mode = MODE_WAIT_ADD;

          sendLCD(
            "Them the",
            "Quet the..."
          );
        }

        // ===== XOA TOAN BO THE =====

        else if (prevKey == '0' &&
                 key == '0')
        {
          deleteAllCards();

          sendLCD(
            "Da xoa tat ca",
            "the da luu"
          );

          beep(500);

          vTaskDelay(
            1500 /
            portTICK_PERIOD_MS
          );

          mode = MODE_NORMAL;

          prevKey = 0;

          resetLCD();
        }

        else if (key == '5')
        {
          mode = MODE_NORMAL;

          prevKey = 0;

          resetLCD();
        }

        prevKey = key;
      }

      // ================================================
      // WAIT RETURN
      // ================================================

      else if (mode == MODE_WAIT_RETURN)
      {
        if (key == '5')
        {
          mode = MODE_NORMAL;

          prevKey = 0;

          resetLCD();
        }
      }

      // ================================================
      // NHAP MK CU
      // ================================================

      else if (mode == MODE_CHANGE_OLD)
      {
        if (key == '#')
        {
          if (old_code == master_code)
          {
            new_code = "";

            mode =
            MODE_CHANGE_NEW;

            sendLCD(
              "Nhap MK moi",
              ""
            );
          }
          else
          {
            sendLCD(
              "Sai MK cu",
              ""
            );

            vTaskDelay(
              1000 /
              portTICK_PERIOD_MS
            );

            mode = MODE_NORMAL;

            resetLCD();
          }

          old_code = "";

          continue;
        }

        old_code += key;

        showStars(
          old_code.length()
        );
      }

      // ================================================
      // NHAP MK MOI
      // ================================================

      else if (mode == MODE_CHANGE_NEW)
      {
        if (key == '#')
        {
          if (new_code.length() > 0)
          {
            master_code = new_code;

            sendLCD(
              "Da doi MK",
              ""
            );

            vTaskDelay(
              1000 /
              portTICK_PERIOD_MS
            );
          }

          new_code = "";

          mode = MODE_NORMAL;

          resetLCD();

          continue;
        }

        new_code += key;

        showStars(
          new_code.length()
        );
      }
    }

    // ==================================================
    // RFID
    // ==================================================

    if (xQueueReceive(
          rfidQueue,
          &rfidMsg,
          10))
    {
      String uid =
      String(rfidMsg.uid);

      // ================================================
      // NORMAL MODE
      // ================================================

      if (mode == MODE_NORMAL)
      {
        bool valid = false;

        bool isMaster = false;

        // ===== MASTER CARD =====

        if (uid == master_rfid)
        {
          valid = true;

          isMaster = true;
        }

        // ===== USER CARD =====

        for (int i = 0;
             i < cardCount;
             i++)
        {
          if (uid == savedCards[i])
          {
            valid = true;
          }
        }

        // ===== VALID CARD =====

        if (valid)
        {
          if (isMaster)
          {
            sendLCD(
              "The MasterCard",
              "Dang mo cua"
            );
          }
          else
          {
            sendLCD(
              "The hop le",
              "Dang mo cua"
            );
          }

          int cmd = 1;

          xQueueSend(
            doorQueue,
            &cmd,
            portMAX_DELAY
          );

          wrong_attempts = 0;
        }

        // ===== INVALID CARD =====

        else
        {
          sendLCD(
            "The khong hop",
            "le"
          );

          for (int i = 0;
               i < 3;
               i++)
          {
            beep(150);

            vTaskDelay(
              150 /
              portTICK_PERIOD_MS
            );
          }

          resetLCD();
        }
      }

      // ================================================
      // ADD CARD
      // ================================================

      else if (mode == MODE_WAIT_ADD)
      {
        if (addCard(uid))
        {
          sendLCD(
            "Them thanh cong",
            ""
          );

          beep(400);
        }
        else
        {
          sendLCD(
            "Da ton tai",
            ""
          );
        }

        vTaskDelay(
          1000 /
          portTICK_PERIOD_MS
        );

        sendLCD(
          "Nhan 5 de ve",
          ""
        );

        mode = MODE_WAIT_RETURN;
      }
    }

    vTaskDelay(
      10 / portTICK_PERIOD_MS
    );
  }
}

// ======================================================
// SETUP
// ======================================================

void setup()
{
  Serial.begin(115200);

  // ====================================================
  // OUTPUT
  // ====================================================

  pinMode(BUZZER_PIN, OUTPUT);

  pinMode(LED_PIN, OUTPUT);

  pinMode(LCD_LIGHT_PIN, OUTPUT);

  digitalWrite(BUZZER_PIN, LOW);

  digitalWrite(LED_PIN, LOW);

  digitalWrite(
    LCD_LIGHT_PIN,
    HIGH
  );

  // ====================================================
  // LCD
  // ====================================================

  lcd.begin(16, 2);

  lcd.print("He thong khoa");

  lcd.setCursor(0, 1);

  lcd.print("Dang khoi tao");

  delay(2000);

  // ====================================================
  // RFID
  // ====================================================

  SPI.begin();

  mfrc522.PCD_Init();

  // ====================================================
  // SERVO
  // ====================================================

  doorServo.attach(SERVO_PIN);

  doorServo.write(0);

  // ====================================================
  // CREATE QUEUE
  // ====================================================

  keypadQueue = xQueueCreate(
    10,
    sizeof(char)
  );

  rfidQueue = xQueueCreate(
    5,
    sizeof(RFIDMessage)
  );

  lcdQueue = xQueueCreate(
    5,
    sizeof(LCDMessage)
  );

  doorQueue = xQueueCreate(
    5,
    sizeof(int)
  );

  // ====================================================
  // CREATE TASK
  // ====================================================

  xTaskCreate(
    TaskKeypad,
    "Keypad",
    256,
    NULL,
    2,
    NULL
  );

  xTaskCreate(
    TaskRFID,
    "RFID",
    512,
    NULL,
    2,
    NULL
  );

  xTaskCreate(
    TaskLCD,
    "LCD",
    256,
    NULL,
    1,
    NULL
  );

  xTaskCreate(
    TaskDoor,
    "Door",
    256,
    NULL,
    2,
    NULL
  );

  xTaskCreate(
    TaskControl,
    "Control",
    1024,
    NULL,
    3,
    NULL
  );

  // ====================================================
  // START FREERTOS
  // ====================================================

  vTaskStartScheduler();
}

// ======================================================
// LOOP
// ======================================================

void loop()
{
}