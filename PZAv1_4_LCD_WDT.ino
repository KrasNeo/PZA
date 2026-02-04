#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <GyverNTC.h>
#include <avr/wdt.h>

LiquidCrystal_I2C lcd(0x27, 20, 4);  //  Объявляем  параметры дисплея (адрес I2C = 0x27, количество столбцов = 20, количество строк = 4)

//Объявляем датчики NTC (пин, R балласта, k термистора, базовая темп, R термистора)
GyverNTC therm1(1, 10000, 3350, 25, 10000);
GyverNTC therm2(0, 10000, 3350, 25, 10000);

//Переменные сравнения изменения температур
float tempOld = 0;
float tempNew = 0;
float term1 = 25;
float term2 = 25;
unsigned long timer = 0;    //Переменная таймеров
const float tempDif = 2;    // Гистерезис теплоносителя (+/-)
float targetTemp = 0;       // Переменная для рассчета требуемой температуры подачи из рассчета: Подача = (targetTemp - t воздуха на улице + ручная подстройка энкодером) + 25%
const int tempStreet = 25;  // Минимальная температура воздуха на улице, при которой отопление не происходит (отключает индикатор и пищалку)

const int relay1 = 9;     // Реле для открытия клапана, управление по минусу
const int relay2 = 8;     // Реле для закрытия клапана, управление по минусу
bool relay1State = HIGH;  // Состояние реле 1
bool relay2State = HIGH;  // Состояние реле 2

float tempCount = 0;            //Переменная для временных подстроек целевой температуры теплоносителя
float currentTemp = 0;          //Переменная для целевой температуры теплоносителя
uint32_t countTimer = 7200000;  //Время после которого автоматически сбросится коррекция целевой температуры

volatile bool flag = 0;  // флаг обновления экрана

//Настройки энкодера
int sw = 0;                         //Переменная нажатия кнопки энкодера
volatile int counter = 0;           //Счётчик поворота энкодера
volatile byte reset = 0, last = 0;  //Переменные для сброса и сравнения
uint32_t btnTimer = 0;              //Таймер кнопки энкодера (антидребезг)
uint32_t relayTimer = 0;            //Таймер включения реле
uint32_t updTime = 1000;            //Таймер обновления данных в серийном порте

//Функция энкодера
void encIsr() {
  byte stt = (PIND & 0b1100) >> 2;  // D2 + D3
  if (reset && stt == 0b11) {
    int prevCount = counter;
    if (last == 0b10) counter--;
    else if (last == 0b01) counter++;
    if (prevCount != counter) flag = 1;
    timer = millis();
  }
  if (!stt) reset = 1;
  last = stt;
}

void setup() {
  Serial.begin(9600);

  //Прерывания на основе поворота энкодера
  attachInterrupt(0, encIsr, CHANGE);
  attachInterrupt(1, encIsr, CHANGE);

  //Инициализация пинов реле и кнопки энкодера
  pinMode(relay1, OUTPUT);
  pinMode(relay2, OUTPUT);
  pinMode(4, INPUT_PULLUP);

  digitalWrite(relay1, relay1State);  // Устанавливаем состояние реле 1
  digitalWrite(relay2, relay2State);  // Устанавливаем состояние реле 2

  //инициализируем дисплей
  lcd.init();       //  Инициируем работу с LCD дисплеем
  lcd.backlight();  //  Включаем подсветку LCD дисплея

  //Неизменяемые надписи
  lcd.setCursor(0, 0);
  lcd.print("Street");
  lcd.setCursor(0, 1);
  lcd.print("Water");
  lcd.setCursor(0, 2);
  lcd.print("Target");

  wdt_enable(WDTO_4S);
}

//Таймер отключения коррекции
void loop() {
  if (counter != 0) {                     //При вращении энкодера происходит временная подстройка целевой температуры теплоносителя
    if (millis() - timer > countTimer) {  //включение таймера на отмену коррекции с момента изменения (по умолчанию 2 часа)
      counter = 0;                        //обнуление счетчика поворота энкодера
      flag = 1;                           //поднятие флага
    }
  }

  //Моментальный сброс коррекции принажатии кнопки энкодера
  bool btnState = !digitalRead(4);  //считывание состояния кнопки энкодера

  if (btnState && millis() - btnTimer > 500) {  //определяем нажатие кнопки с антидребезгом по умолчанию 0,5 сек
    btnTimer = millis();                        //сброс таймера нажатия кнопки после каждого нажатия
    counter = 0;                                //обнуление счетчика поворота энкодера
    flag = 1;                                   //поднятие флага
  }

  static uint32_t tmr;
  if (millis() - tmr >= updTime) {
    tmr = millis();
  term1 = (95 * term1) + (5 * therm1.getTempAverage());
  int intTerm1 = term1;
  term1 = intTerm1 * 0.01;
  term2 = (95 * term2) + (5 * therm2.getTempAverage());
  int intTerm2 = term2;
  term2 = intTerm2 * 0.01;
  targetTemp = 106 + (0.03 * term1) - (2600 / (50 - term1));
  if (term1 > 25) {
    targetTemp = 2;
  }
  tempNew = term1 + term2;  //присвоение суммы текущих показаний переменной сравнения изменений температур

  //Отправка данных в серийный порт
    /*Serial.print("Улица: ");
    Serial.println(term1, 1);
    Serial.print("Теплоноситель: ");
    Serial.println(term2, 1);
    Serial.print("Целевая температура: ");
    Serial.println(currentTemp, 1);
    Serial.println();*/


    if (tempOld != tempNew) flag = 1;  //при изменении температур поднимается флаг

    //определяем данные показаний уличного датчика (от этого зависит положение данных на экране)
    lcd.setCursor(15, 0);

    //если температура >= 10 градусов или > -10 и <= 0, то используем один пробел перед выводом данных
    if (term1 >= 9.9 || (term1 > -9.9 && term1 <= 0)) {
      lcd.print(" ");
    }

    //если температура < 10 градусов, то используем два пробела перед выводом данных
    if (term1 < 9.9 && term1 >= 0) {
      lcd.print("  ");
    }

    //иначе, если температура на улице <= -10 градусов, тогда отступы не нужны
    lcd.print(term1, 1);
    lcd.setCursor(16, 1);
    lcd.print(term2, 1);
  }


  //Обновление выводимой информации при изменении регистрируемых данных
  if (flag) {

    tempCount = counter;                     //присвоение переменной коррекции значения равного повороту энкодера
    currentTemp = (tempCount + targetTemp);  // Вычисляем необходимую температуру теплоносителя
    lcd.setCursor(16, 2);
    lcd.print(currentTemp, 1);
    lcd.setCursor(0, 3);

    if (currentTemp < term2 - tempDif) {  // Если температура минус гистерезис выше целевой, то включаем реле 1 и выключаем реле 2
      relay1State = 0;
      relay2State = 1;
      lcd.print("Relay Cool");
    }

    else if (currentTemp > term2) {  // Если температура плюс гистерезис ниже целевой, выключаем реле 1 и включаем реле 2
      relay1State = 1;
      relay2State = 0;
      lcd.print("Relay Heat");
    }

    else {  // Если температура равна целевой, оставляем оба реле в выключенном состоянии
      relay1State = 1;
      relay2State = 1;
      lcd.print("Relay Off ");
    }

    if (millis() - relayTimer >= 1500) {  //Таймер обновления показаний
      digitalWrite(relay1, 1);
      digitalWrite(relay2, 1);
    }
    if (millis() - relayTimer >= 10000) {  //Таймер обновления показаний
      relayTimer = millis();
      digitalWrite(relay1, relay1State);  // Устанавливаем состояние реле 1
      digitalWrite(relay2, relay2State);  // Устанавливаем состояние реле 2
    }
    tempOld = tempNew;
    flag = 0;
    reset = 0;
  }
  wdt_reset();
}