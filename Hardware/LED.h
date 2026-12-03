#ifndef __LED_H
#define __LED_H

#define LED_PIN_PORT		GPIOB
#define RED_PIN					GPIO_Pin_12
#define YELLOW_PIN			GPIO_Pin_13
#define GREEN_PIN				GPIO_Pin_14

void LED_Init(void);
void RED_LED_ON(void);
void YELLOW_LED_ON(void);
void GREEN_LED_ON(void);
void RED_LED_OFF(void);
void YELLOW_LED_OFF(void);
void GREEN_LED_OFF(void);

#endif
