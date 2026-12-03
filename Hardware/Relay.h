#ifndef __RELAY_H
#define __RELAY_H

#define RELAY_PIN_PORT		GPIOB
#define RELAY_PIN					GPIO_Pin_1

void Relay_Init(void);
void Relay_ON(void);
void Relay_OFF(void);
void Relay_Toggle(void);

#endif
