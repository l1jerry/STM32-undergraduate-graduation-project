#ifndef __HCSR501_H
#define __HCSR501_H

#define HCSR501_PORT 	GPIOB
#define HCSR501_PIN 	GPIO_Pin_0

void HCSR501_Init(void);
uint8_t HCSR501_IsHuman(void);

#endif
