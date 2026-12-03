#ifndef __BUZZER_H
#define __BUZZER_H

#define BUZZER_PIN_PORT		GPIOB
#define BUZZER_PIN				GPIO_Pin_5

void Buzzer_Init(void);
void Buzzer_ON(void);
void Buzzer_OFF(void);
void Buzzer_Toggle(void);

#endif
