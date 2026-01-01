#include <Arduino.h>
#include <stdint.h>

// =====================================================
// DISPLAY (COMMON CATHODE)
// =====================================================
#define SEG_ACTIVE_LOW  0
#define DIG_ACTIVE_LOW  1

// =====================================================
// TIPOS
// =====================================================
struct btn_t {
  uint8_t stable;
  uint8_t cnt;
  volatile bool event;
};

enum player_t : uint8_t { PLAYER_1 = 0, PLAYER_2 = 1 };

// =====================================================
// PINOS
// =====================================================
static const uint8_t SEG_PINS[8] = {2,3,4,5,6,7,8,9};
static const uint8_t DIG_PINS[4] = {10,11,12,13};

static const uint8_t BTN_P1    = A4;
static const uint8_t BTN_P2    = A5;
static const uint8_t BTN_START = A0;
static const uint8_t BTN_RESET = A1;

static const uint8_t LED_P1 = A3;
static const uint8_t LED_P2 = A2;     // D0
static const uint8_t BUZZER_PIN = 0;

// =====================================================
// MAPA 7 SEGMENTOS
// =====================================================
static const uint8_t seg_map[10] = {
  0b00111111,0b00000110,0b01011011,0b01001111,
  0b01100110,0b01101101,0b01111101,0b00000111,
  0b01111111,0b01101111
};

// =====================================================
// PRESETS
// =====================================================
static const uint16_t presets_min[] = {10,15,30};
static const uint8_t PRESET_COUNT = sizeof(presets_min)/sizeof(presets_min[0]);
volatile uint8_t preset_idx = 0;

// =====================================================
// ESTADO
// =====================================================
volatile uint32_t time_sec[2] = {600,600};
volatile player_t active_player = PLAYER_1;
volatile bool running = false;

// display
volatile uint8_t disp[4];
volatile uint8_t dp_mask;
volatile uint8_t mux_idx = 0;

// tempo
volatile uint16_t ms_counter = 0;

// blink LED
volatile uint16_t blink_ms = 0;
volatile bool blink_on = true;

// buzzer FSM
volatile bool buzzer_active = false;
volatile uint8_t buzzer_step = 0;
volatile uint16_t buzzer_ms = 0;

// botões
volatile btn_t btn_p1    = {1,0,false};
volatile btn_t btn_p2    = {1,0,false};
volatile btn_t btn_start = {1,0,false};
volatile btn_t btn_reset = {1,0,false};

// =====================================================
// IO
// =====================================================
static inline void segWrite(uint8_t p,bool on){ digitalWrite(p,on?HIGH:LOW); }
static inline void digWrite(uint8_t p,bool on){ digitalWrite(p,on?LOW:HIGH); }

static inline void digitsOff(){
  for(uint8_t i=0;i<4;i++) digWrite(DIG_PINS[i],false);
}

static inline void setSegments(uint8_t pat){
  for(uint8_t i=0;i<8;i++) segWrite(SEG_PINS[i],(pat>>i)&1);
}

// =====================================================
// DEBOUNCE
// =====================================================
static inline void debounce_btn(volatile btn_t* b,uint8_t raw){
  if(raw==b->stable){
    if(b->cnt) b->cnt--;
  } else {
    if(++b->cnt>=20){
      b->stable=raw; b->cnt=0;
      if(raw==0) b->event=true;
    }
  }
}

static inline bool btn_is_pressed(volatile btn_t* b){
  return b->stable==0;
}

// =====================================================
// DISPLAY
// =====================================================
static void fill_display(uint32_t sec){
  uint32_t m=sec/60, s=sec%60;
  disp[0]=(m/10)%10;
  disp[1]=m%10;
  disp[2]=s/10;
  disp[3]=s%10;
  dp_mask=(1<<1);
}

// =====================================================
// PRESETS
// =====================================================
static void apply_preset_to_both(){
  uint32_t t=(uint32_t)presets_min[preset_idx]*60UL;
  time_sec[0]=t; time_sec[1]=t;
}

static void next_preset(){
  if(++preset_idx>=PRESET_COUNT) preset_idx=0;
  apply_preset_to_both();
}

// =====================================================
// LEDS (sempre aceso + pisca últimos 10s)
// =====================================================
static inline void update_turn_leds(){
  uint32_t t=time_sec[active_player];
  bool blink=(running && t<=10 && t>0);

  bool p1=(active_player==PLAYER_1);
  bool p2=(active_player==PLAYER_2);

  if(blink){
    if(active_player==PLAYER_1) p1=blink_on;
    else                        p2=blink_on;
  }

  digitalWrite(LED_P1,p1?HIGH:LOW);
  digitalWrite(LED_P2,p2?HIGH:LOW);
}

// =====================================================
// BUZZER FSM (3 bipes)
// =====================================================
static inline void start_buzzer_triple(){
  buzzer_active=true;
  buzzer_step=0;
  buzzer_ms=0;
}

static inline void buzzer_fsm_tick(){
  if(!buzzer_active) return;

  buzzer_ms++;

  switch(buzzer_step){
    case 0: digitalWrite(BUZZER_PIN,HIGH); if(buzzer_ms>=150){buzzer_ms=0;buzzer_step++;} break;
    case 1: digitalWrite(BUZZER_PIN,LOW ); if(buzzer_ms>=150){buzzer_ms=0;buzzer_step++;} break;
    case 2: digitalWrite(BUZZER_PIN,HIGH); if(buzzer_ms>=150){buzzer_ms=0;buzzer_step++;} break;
    case 3: digitalWrite(BUZZER_PIN,LOW ); if(buzzer_ms>=150){buzzer_ms=0;buzzer_step++;} break;
    case 4: digitalWrite(BUZZER_PIN,HIGH); if(buzzer_ms>=150){buzzer_ms=0;buzzer_step++;} break;
    case 5: digitalWrite(BUZZER_PIN,LOW ); buzzer_active=false; break;
  }
}

// =====================================================
// TIMER1 – 1ms
// =====================================================
ISR(TIMER1_COMPA_vect){
  static uint8_t mux_div=0;
  if(++mux_div>=4){
    mux_div=0;
    digitsOff();
    uint8_t pat=seg_map[disp[mux_idx]];
    if((dp_mask>>mux_idx)&1) pat|=0b10000000;
    setSegments(pat);
    digWrite(DIG_PINS[mux_idx],true);
    mux_idx=(mux_idx+1)&3;
  }

  debounce_btn(&btn_p1,digitalRead(BTN_P1));
  debounce_btn(&btn_p2,digitalRead(BTN_P2));
  debounce_btn(&btn_start,digitalRead(BTN_START));
  debounce_btn(&btn_reset,digitalRead(BTN_RESET));

  buzzer_fsm_tick();

  if(++blink_ms>=500){ blink_ms=0; blink_on=!blink_on; update_turn_leds(); }

  if(++ms_counter>=1000){
    ms_counter=0;
    if(running && time_sec[active_player]>0){
      time_sec[active_player]--;
      if(time_sec[active_player]==0){
        running=false;
        start_buzzer_triple();
      }
    }
    fill_display(time_sec[active_player]);
    update_turn_leds();
  }
}

// =====================================================
// SETUP / LOOP
// =====================================================
void setup(){
  for(uint8_t i=0;i<8;i++) pinMode(SEG_PINS[i],OUTPUT);
  for(uint8_t i=0;i<4;i++) pinMode(DIG_PINS[i],OUTPUT);

  pinMode(BTN_P1,INPUT_PULLUP);
  pinMode(BTN_P2,INPUT_PULLUP);
  pinMode(BTN_START,INPUT_PULLUP);
  pinMode(BTN_RESET,INPUT_PULLUP);

  pinMode(LED_P1,OUTPUT);
  pinMode(LED_P2,OUTPUT);
  pinMode(BUZZER_PIN,OUTPUT);
  digitalWrite(BUZZER_PIN,LOW);

  apply_preset_to_both();
  fill_display(time_sec[active_player]);
  update_turn_leds();

  noInterrupts();
  TCCR1A=0; TCCR1B=0; TCNT1=0;
  OCR1A=249;
  TCCR1B|=(1<<WGM12)|(1<<CS11)|(1<<CS10);
  TIMSK1|=(1<<OCIE1A);
  interrupts();
}

void loop(){
  static bool combo=false;

  bool s=btn_is_pressed(&btn_start);
  bool r=btn_is_pressed(&btn_reset);

  if(!running && s && r){
    if(!combo){ combo=true; next_preset(); fill_display(time_sec[active_player]); }
    btn_start.event=false; btn_reset.event=false;
    return;
  } else combo=false;

  if(btn_start.event){
    btn_start.event=false;
    if(!buzzer_active) running=!running;
  }

  if(btn_p1.event){
    btn_p1.event=false;
    active_player=PLAYER_1;
    fill_display(time_sec[active_player]);
    update_turn_leds();
  }

  if(btn_p2.event){
    btn_p2.event=false;
    active_player=PLAYER_2;
    fill_display(time_sec[active_player]);
    update_turn_leds();
  }

  if(btn_reset.event){
    btn_reset.event=false;
    apply_preset_to_both();
    running=false;
    active_player=PLAYER_1;
    buzzer_active=false;
    digitalWrite(BUZZER_PIN,LOW);
    fill_display(time_sec[active_player]);
    update_turn_leds();
  }
}
