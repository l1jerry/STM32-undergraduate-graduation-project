#include "stm32f10x.h"                  // Device header
#include "Buzzer.h"

void Buzzer_Init(void)
{
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB,ENABLE);
	
	GPIO_InitTypeDef GPIO_InitStruct;
	GPIO_InitStruct.GPIO_Mode=GPIO_Mode_Out_PP;
	GPIO_InitStruct.GPIO_Pin=BUZZER_PIN;
	GPIO_InitStruct.GPIO_Speed=GPIO_Speed_50MHz;
	
	GPIO_Init(BUZZER_PIN_PORT,&GPIO_InitStruct);
	
	GPIO_SetBits(BUZZER_PIN_PORT,BUZZER_PIN);
}

void Buzzer_ON(void)
{
	GPIO_ResetBits(BUZZER_PIN_PORT,BUZZER_PIN);
}

void Buzzer_OFF(void)
{
	GPIO_SetBits(BUZZER_PIN_PORT,BUZZER_PIN);
}

void Buzzer_Toggle(void)
{
	uint8_t state=GPIO_ReadInputDataBit(BUZZER_PIN_PORT,BUZZER_PIN);
	GPIO_WriteBit(BUZZER_PIN_PORT,BUZZER_PIN,(BitAction)(1-state));
}
