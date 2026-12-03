#include "stm32f10x.h"                  // Device header
#include "Relay.h"

void Relay_Init(void)
{
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB,ENABLE);
	
	GPIO_InitTypeDef GPIO_InitStruct;
	GPIO_InitStruct.GPIO_Mode=GPIO_Mode_Out_PP;
	GPIO_InitStruct.GPIO_Pin=RELAY_PIN;
	GPIO_InitStruct.GPIO_Speed=GPIO_Speed_50MHz;
	
	GPIO_Init(RELAY_PIN_PORT,&GPIO_InitStruct);
	
	GPIO_ResetBits(RELAY_PIN_PORT,RELAY_PIN);
}

void Relay_ON(void)
{
	GPIO_SetBits(RELAY_PIN_PORT,RELAY_PIN);
}

void Relay_OFF(void)
{
	GPIO_ResetBits(RELAY_PIN_PORT,RELAY_PIN);
}

void Relay_Toggle(void)
{
	uint8_t state=GPIO_ReadInputDataBit(RELAY_PIN_PORT,RELAY_PIN);
	GPIO_WriteBit(RELAY_PIN_PORT,RELAY_PIN,(BitAction)(1-state));
}
