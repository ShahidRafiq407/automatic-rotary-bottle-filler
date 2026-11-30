/*
 * ============================================================================
 *  HIGH-PRECISION ROTARY BOTTLE FILLING SYSTEM (400-STEP HALF-STEP + L298N)
 *  Controller : STM32F103C8T6 (Blue Pill)
 *  Motor Drv  : L298N in 8-State Half-Step Mode (0.9 deg/step = ~1mm at rim)
 *  Zero External Libraries Needed!
 * ============================================================================
 *  EXACT PINOUT:
 *    L298N IN1        -> PA6
 *    L298N IN2        -> PA5
 *    L298N IN3        -> PA4
 *    L298N IN4        -> PA3
 *    Green LED  (+)   -> PA2  (All 3 Bottles Done)
 *    Yellow LED (+)   -> PA1  (Pump Filling ON)
 *    Red LED    (+)   -> PA7  (Searching / Bottle Not Found)
 *    Active Buzzer    -> PA8
 *    I2C LCD1602 SCL  -> PB6
 *    I2C LCD1602 SDA  -> PB7
 *    5V Relay IN      -> PB12 (Controls 12V Water Pump)
 *    3-Pin IR OUT     -> PB13 (Mounted right before/at Water Nozzle)
 *    Onboard LED      -> PC13
 * ============================================================================
 */

#include <Arduino.h>
#include <Wire.h>

// ============================================================================
// 1. CALIBRATION & USER SETTINGS (400 HALF-STEPS = 1 FULL REVOLUTION)
// ============================================================================
#define FILL_TIME_MS               7500UL   // Exact 2.50 seconds pump ON per bottle
#define ANTI_DRIP_DELAY_MS         2000UL   // Exact 2.00 seconds drip wait after pump OFF
#define TOTAL_BOTTLES_TO_FILL      3        // Permanent stop after 3 bottles

// Half-Step Speeds (400 half-steps/rev -> ~1mm per half-step on 5" disc)
#define START_SPEED_RPM            14.0f    // Gentle start RPM (prevents stalling)
#define SEARCH_SPEED_RPM           32.0f    // Smooth search speed between bottles
#define CRAWL_SPEED_RPM            10.0f    // Ultra-slow precision creep to nozzle center
#define RAMP_STEP_DECREMENT_US     150      // Smooth acceleration ramp

// Direction: true = Clockwise (CV), false = Counter-Clockwise (CCV)
#define SPIN_CLOCKWISE             true

// Half-steps from the moment IR detects bottle/marker leading edge to exact mouth center:
// (1 half-step ≈ 1mm on 5" disc. Increase if bottle stops before pipe; decrease if past pipe)
#define CENTER_OFFSET_HALFSTEPS    22

// Half-steps of continuous EMPTY IR reading required to confirm previous bottle has cleared
// (10 half-steps ≈ 10mm — safely clears bottle inside the tight 1.5" gap!)
#define CLEAR_CONFIRM_HALFSTEPS    10

// Safety timeout: 1200 half-steps = 3 full wheel revolutions
#define MAX_SEARCH_HALFSTEPS       1200

// Relay on PB12: true = active-LOW/open-drain, false = active-HIGH/push-pull
#define RELAY_ACTIVE_LOW           true

// IR Sensor polarity: LOW (0V) when bottle/marker is in front, HIGH when empty
#define IR_BOTTLE_DETECTED         LOW

// ============================================================================
// 2. PIN DEFINITIONS
// ============================================================================
#define IN1_PIN                    GPIO_PIN_6
#define IN1_PORT                   GPIOA
#define IN2_PIN                    GPIO_PIN_5
#define IN2_PORT                   GPIOA
#define IN3_PIN                    GPIO_PIN_4
#define IN3_PORT                   GPIOA
#define IN4_PIN                    GPIO_PIN_3
#define IN4_PORT                   GPIOA

#define PIN_LED_GREEN              PA2
#define PIN_LED_YELLOW             PA1
#define PIN_LED_RED                PA7

#define PIN_BUZZER                 PA8
#define PIN_RELAY                  GPIO_PIN_12
#define RELAY_PORT                 GPIOB
#define PIN_IR_SENSOR              PB13
#define PIN_ONBOARD_LED            PC13

#if RELAY_ACTIVE_LOW
  #define PUMP_ON_LEVEL            GPIO_PIN_RESET
  #define PUMP_OFF_LEVEL           GPIO_PIN_SET
  #define PUMP_OUTPUT_MODE         GPIO_MODE_OUTPUT_OD
#else
  #define PUMP_ON_LEVEL            GPIO_PIN_SET
  #define PUMP_OFF_LEVEL           GPIO_PIN_RESET
  #define PUMP_OUTPUT_MODE         GPIO_MODE_OUTPUT_PP
#endif

TIM_HandleTypeDef htim2;
int halfStepState = 1; // 1 to 8
bool allDone = false;
uint32_t currentDelayUs = 10000;

// ============================================================================
// 3. BUILT-IN ZERO-DEPENDENCY I2C LCD1602 (PCF8574) DRIVER
// ============================================================================
static uint8_t lcdAddr = 0x27;
static const uint8_t LCD_BACKLIGHT = 0x08;
static const uint8_t LCD_EN        = 0x04;
static const uint8_t LCD_RS        = 0x01;

void lcdExpanderWrite(uint8_t data) {
  Wire.beginTransmission(lcdAddr);
  Wire.write(data | LCD_BACKLIGHT);
  Wire.endTransmission();
}

void lcdWrite4Bits(uint8_t nibbleWithFlags) {
  lcdExpanderWrite(nibbleWithFlags | LCD_EN);
  delayMicroseconds(2);
  lcdExpanderWrite(nibbleWithFlags & ~LCD_EN);
  delayMicroseconds(50);
}

void lcdSend(uint8_t value, uint8_t mode) {
  lcdWrite4Bits((value & 0xF0) | mode);
  lcdWrite4Bits(((value << 4) & 0xF0) | mode);
}

void lcdCommand(uint8_t cmd) {
  lcdSend(cmd, 0);
  if (cmd == 0x01 || cmd == 0x02) delay(3);
}

void lcdInitAuto() {
  uint8_t candidates[] = {0x27, 0x3F};
  for (uint8_t i = 0; i < 2; i++) {
    Wire.beginTransmission(candidates[i]);
    if (Wire.endTransmission() == 0) {
      lcdAddr = candidates[i];
      break;
    }
  }
  delay(50);
  lcdExpanderWrite(0);
  delay(50);
  lcdWrite4Bits(0x30); delayMicroseconds(4500);
  lcdWrite4Bits(0x30); delayMicroseconds(4500);
  lcdWrite4Bits(0x30); delayMicroseconds(150);
  lcdWrite4Bits(0x20); delayMicroseconds(150);

  lcdCommand(0x28);
  lcdCommand(0x0C);
  lcdCommand(0x01);
  lcdCommand(0x06);
}

void lcdPrintRow(uint8_t row, const char *text) {
  lcdCommand(0x80 | (row == 0 ? 0x00 : 0x40));
  bool ended = false;
  for (uint8_t i = 0; i < 16; i++) {
    char ch = ' ';
    if (!ended) {
      if (text[i] == '\0') ended = true;
      else ch = text[i];
    }
    lcdSend((uint8_t)ch, LCD_RS);
  }
}

void lcdPrint(const char *line1, const char *line2) {
  lcdPrintRow(0, line1);
  lcdPrintRow(1, line2);
}

// ============================================================================
// 4. 8-STATE HALF-STEP L298N DRIVER (0.9° RESOLUTION + MAGNETIC BRAKE)
// ============================================================================

void motorDelayUs(uint32_t delayUs) {
  if (delayUs < 60000) {
    __HAL_TIM_SET_COUNTER(&htim2, 0);
    while (__HAL_TIM_GET_COUNTER(&htim2) < delayUs);
  } else {
    HAL_Delay(delayUs / 1000);
  }
}

void applyHalfStepOutputs(int state) {
  switch (state) {
    case 1: // Full Step 1 (Coil A+, Coil B-)
      HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_SET);
      break;
    case 2: // Half Step 1->2 (Coil A+ only)
      HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_RESET);
      break;
    case 3: // Full Step 2 (Coil A+, Coil B+)
      HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_RESET);
      break;
    case 4: // Half Step 2->3 (Coil B+ only)
      HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_RESET);
      break;
    case 5: // Full Step 3 (Coil A-, Coil B+)
      HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_RESET);
      break;
    case 6: // Half Step 3->4 (Coil A- only)
      HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_RESET);
      break;
    case 7: // Full Step 4 (Coil A-, Coil B-)
      HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_SET);
      HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_SET);
      break;
    case 8: // Half Step 4->1 (Coil B- only)
    default:
      halfStepState = 8;
      HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_SET);
      break;
  }
}

void motorOff() {
  // Releases coils so L298N stays completely cool when stopped
  HAL_GPIO_WritePin(IN1_PORT, IN1_PIN, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(IN2_PORT, IN2_PIN, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(IN3_PORT, IN3_PIN, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(IN4_PORT, IN4_PIN, GPIO_PIN_RESET);
}

void holdMagneticBrake() {
  // Locks current rotor position electrically so disc stops with ZERO overshoot
  applyHalfStepOutputs(halfStepState);
}

void resetRamp() {
  float startRpm = (START_SPEED_RPM < 5.0f) ? 5.0f : START_SPEED_RPM;
  // 400 half-steps/rev -> 60,000,000 / 400 = 150,000
  currentDelayUs = (uint32_t)(150000.0f / startRpm);
  holdMagneticBrake();
  HAL_Delay(15);
}

void stepOneHalfStep(float targetRpm) {
  if (targetRpm < 5.0f) targetRpm = 5.0f;
  uint32_t targetDelayUs = (uint32_t)(150000.0f / targetRpm);

  if (currentDelayUs > targetDelayUs) {
    if (currentDelayUs - targetDelayUs > RAMP_STEP_DECREMENT_US) {
      currentDelayUs -= RAMP_STEP_DECREMENT_US;
    } else {
      currentDelayUs = targetDelayUs;
    }
  } else {
    currentDelayUs = targetDelayUs;
  }

  if (SPIN_CLOCKWISE) {
    halfStepState++;
    if (halfStepState > 8) halfStepState = 1;
  } else {
    halfStepState--;
    if (halfStepState < 1) halfStepState = 8;
  }

  applyHalfStepOutputs(halfStepState);
  motorDelayUs(currentDelayUs);
}

void moveHalfStepsAtSpeed(int count, float rpm) {
  for (int i = 0; i < count; i++) {
    stepOneHalfStep(rpm);
  }
}

// ============================================================================
// 5. PERIPHERAL & EDGE-DETECTION HELPERS
// ============================================================================

void setPump(bool on) {
  HAL_GPIO_WritePin(RELAY_PORT, PIN_RELAY, on ? PUMP_ON_LEVEL : PUMP_OFF_LEVEL);
}

void setLEDs(bool green, bool yellow, bool red) {
  digitalWrite(PIN_LED_GREEN,  green  ? HIGH : LOW);
  digitalWrite(PIN_LED_YELLOW, yellow ? HIGH : LOW);
  digitalWrite(PIN_LED_RED,    red    ? HIGH : LOW);
}

void beep(uint16_t ms) {
  digitalWrite(PIN_BUZZER, HIGH);
  delay(ms);
  digitalWrite(PIN_BUZZER, LOW);
}

// Fast 3-sample digital glitch filter (60us total)
bool isIrTriggered() {
  uint8_t hits = 0;
  for (uint8_t i = 0; i < 3; i++) {
    if (digitalRead(PIN_IR_SENSOR) == IR_BOTTLE_DETECTED) hits++;
    motorDelayUs(20);
  }
  return (hits == 3);
}

// ============================================================================
// 6. PRECISION EDGE-TO-CENTER STATE MACHINE
// ============================================================================

void seekAndCenterNextBottle(int bottleIndex) {
  char line1[17];
  snprintf(line1, sizeof(line1), "Finding Btl %d/%d", bottleIndex, TOTAL_BOTTLES_TO_FILL);

  while (true) {
    setLEDs(false, false, true); // Red LED ON while searching / not found
    lcdPrint(line1, "Seeking Edge..  ");
    resetRamp();

    int stepsSearched = 0;
    int consecutiveEdgeHits = 0;
    bool edgeLocked = false;

    // 1) Rotate until leading edge of bottle/marker is cleanly caught (3 consecutive half-steps)
    while (stepsSearched < MAX_SEARCH_HALFSTEPS) {
      stepOneHalfStep(SEARCH_SPEED_RPM);
      stepsSearched++;

      if (isIrTriggered()) {
        consecutiveEdgeHits++;
        if (consecutiveEdgeHits >= 3) {
          edgeLocked = true;
          break;
        }
      } else {
        consecutiveEdgeHits = 0;
      }
    }

    if (edgeLocked) {
      // 2) Edge caught! Drop to 10 RPM crawl to center bottle mouth under pipe
      lcdPrint(line1, "Centering Mouth.");
      moveHalfStepsAtSpeed(CENTER_OFFSET_HALFSTEPS, CRAWL_SPEED_RPM);

      // 3) Engage active magnetic brake and settle briefly (30ms) before relay turns ON
      holdMagneticBrake();
      delay(30);
      return;
    }

    // Safety fallback if wheel completed 3 full turns with no bottle detected (Red LED stays ON)
    setLEDs(false, false, true);
    motorOff();
    beep(200);
    lcdPrint("No Bottle Found!", "Check IR/Marker ");
    while (!isIrTriggered()) {
      delay(50);
    }
  }
}

void clearCurrentBottleEdge(int bottleIndex) {
  char line1[17];
  snprintf(line1, sizeof(line1), "Btl %d/%d Filled!", bottleIndex, TOTAL_BOTTLES_TO_FILL);
  lcdPrint(line1, "Clearing Edge...");
  setLEDs(false, false, true); // Red LED ON while moving wheel to next bottle

  resetRamp();
  int stepsMoved = 0;
  int consecutiveEmpty = 0;

  // Step forward until IR sees 10 consecutive EMPTY half-steps (~10mm past trailing edge)
  while (consecutiveEmpty < CLEAR_CONFIRM_HALFSTEPS) {
    stepOneHalfStep(SEARCH_SPEED_RPM);
    stepsMoved++;

    if (!isIrTriggered()) {
      consecutiveEmpty++;
    } else {
      consecutiveEmpty = 0;
    }

    // If IR stays stuck ON for > 180 half-steps (~180mm), IR sensitivity is too high
    if (stepsMoved > 180) {
      setLEDs(false, false, true);
      motorOff();
      beep(300);
      lcdPrint("IR Stuck ON!    ", "Turn IR Pot <<  ");
      while (isIrTriggered()) {
        delay(100);
      }
      delay(300);
      resetRamp();
      consecutiveEmpty = 0;
      stepsMoved = 0;
    }
  }
}

void fillCurrentBottle(int bottleIndex) {
  // Keep magnetic brake locked during filling so water flow cannot push bottle off-center
  holdMagneticBrake();

  char line1[17];
  snprintf(line1, sizeof(line1), "Filling Btl %d/%d", bottleIndex, TOTAL_BOTTLES_TO_FILL);
  lcdPrint(line1, "Pump ON (2.5s)..");

  // Blink yellow throughout filling.
  setLEDs(false, true, false);
  setPump(true);
  const uint32_t fillStartedMs = millis();

  constexpr uint32_t yellowBlinkIntervalMs = 250;
  for (uint32_t elapsedMs = 0; elapsedMs < FILL_TIME_MS;
       elapsedMs = millis() - fillStartedMs) {
    const bool yellowOn = (elapsedMs / yellowBlinkIntervalMs) % 2 == 0;
    digitalWrite(PIN_LED_YELLOW, yellowOn ? HIGH : LOW);

    const uint32_t untilToggleMs = yellowBlinkIntervalMs - elapsedMs % yellowBlinkIntervalMs;
    const uint32_t remainingMs = FILL_TIME_MS - elapsedMs;
    delay(remainingMs < untilToggleMs ? remainingMs : untilToggleMs);
  }

  // Turn the pump and LEDs off before the drip wait.
  setPump(false);
  setLEDs(false, false, false);

  // Wait exact 2.00 seconds after pump OFF before stepper moves
  lcdPrint(line1, "Drip Wait 2.0s..");
  delay(ANTI_DRIP_DELAY_MS);
}

// ============================================================================
// 7. SETUP & MAIN LOOP
// ============================================================================

void setup() {
  // 1) Enable the PB12 port clock, then set relay OFF before enabling the output.
  __HAL_RCC_GPIOB_CLK_ENABLE();
  setPump(false);

  GPIO_InitTypeDef relayConfig = {};
  relayConfig.Pin = PIN_RELAY;
  relayConfig.Mode = PUMP_OUTPUT_MODE;
  relayConfig.Pull = GPIO_NOPULL;
  relayConfig.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(RELAY_PORT, &relayConfig);

  pinMode(PA3, OUTPUT);
  pinMode(PA4, OUTPUT);
  pinMode(PA5, OUTPUT);
  pinMode(PA6, OUTPUT);
  motorOff();

  // 2) TIM2 1MHz microsecond timer
  __HAL_RCC_TIM2_CLK_ENABLE();
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = (SystemCoreClock / 1000000) - 1;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 0xFFFF;
  HAL_TIM_Base_Init(&htim2);
  HAL_TIM_Base_Start(&htim2);
  halfStepState = 1;

  // 3) LEDs, Buzzer, IR Sensor
  pinMode(PIN_LED_GREEN, OUTPUT);
  pinMode(PIN_LED_YELLOW, OUTPUT);
  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_ONBOARD_LED, OUTPUT);

  #if (IR_BOTTLE_DETECTED == LOW)
    pinMode(PIN_IR_SENSOR, INPUT_PULLUP);
  #else
    pinMode(PIN_IR_SENSOR, INPUT_PULLDOWN);
  #endif

  digitalWrite(PIN_BUZZER, LOW);
  digitalWrite(PIN_ONBOARD_LED, LOW);

  // Flash all three status LEDs during the short power-on beep.
  setLEDs(true, true, true);
  beep(100);
  setLEDs(false, false, false);

  // 4) I2C1 & LCD1602
  Wire.setSDA(PB7);
  Wire.setSCL(PB6);
  Wire.begin();
  Wire.setClock(100000);
  lcdInitAuto();

  // 5) Run 3-Bottle Filling Batch
  for (int btl = 1; btl <= TOTAL_BOTTLES_TO_FILL; btl++) {
    // At startup, if IR sensor already sees a bottle, skip stepper search and fill immediately!
    if (btl == 1 && isIrTriggered()) {
      lcdPrint("Btl 1/3 Detected", "Pump ON (2.5s)..");
    } else {
      seekAndCenterNextBottle(btl);
    }

    fillCurrentBottle(btl);

    if (btl < TOTAL_BOTTLES_TO_FILL) {
      clearCurrentBottleEdge(btl);
    }
  }

  // 6) All 3 Bottles Complete -> Stop Motor/Pump, Green LED ON, 2 Beeps
  setPump(false);
  digitalWrite(PIN_BUZZER, LOW);
  motorOff();
  setLEDs(true, false, false); // Green LED ON = All 3 Done!
  lcdPrint("All 3 Filled! OK", "System Stopped! ");
  beep(150); delay(120); beep(150); // 2 beeps on completion

  allDone = true;
}

void loop() {
  if (allDone) {
    digitalWrite(PIN_ONBOARD_LED, !digitalRead(PIN_ONBOARD_LED));
    delay(1000);
  }
}