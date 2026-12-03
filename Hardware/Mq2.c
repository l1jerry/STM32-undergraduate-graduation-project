#include "stm32f10x.h"                  // Device header
#include "Mq2.h"
#include "math.h"

static float   R0       = 0.0f;
static uint8_t R0_Calib = 0;

void Adc_Init(void)
{
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_ADC1|RCC_APB2Periph_GPIOA,ENABLE);//使能时钟
	RCC_ADCCLKConfig(RCC_PCLK2_Div6);//配置 ADC 预分频
	
	GPIO_InitTypeDef GPIO_InitStruct;
	GPIO_InitStruct.GPIO_Mode=GPIO_Mode_AIN;
	GPIO_InitStruct.GPIO_Pin=MQ2_PIN;
	GPIO_InitStruct.GPIO_Speed=GPIO_Speed_50MHz;
	GPIO_Init(MQ2_PORT,&GPIO_InitStruct);
	
	GPIO_SetBits(MQ2_PORT,MQ2_PIN);
	
	ADC_DeInit(ADC1);
	ADC_InitTypeDef Adc_InitStruct;
	Adc_InitStruct.ADC_ContinuousConvMode=DISABLE;//不连续扫描
	Adc_InitStruct.ADC_DataAlign=ADC_DataAlign_Right;
	Adc_InitStruct.ADC_ExternalTrigConv=ADC_ExternalTrigConv_None;
	Adc_InitStruct.ADC_Mode=ADC_Mode_Independent;
	Adc_InitStruct.ADC_NbrOfChannel=1;
	Adc_InitStruct.ADC_ScanConvMode=DISABLE;
	ADC_Init(ADC1,&Adc_InitStruct);
	
	ADC_Cmd(ADC1,ENABLE);
	
	ADC_ResetCalibration(ADC1);
	while(ADC_GetResetCalibrationStatus(ADC1));
	ADC_StartCalibration(ADC1);
	while(ADC_GetCalibrationStatus(ADC1));
}

uint16_t Get_Adc(uint8_t ch)
{
	ADC_RegularChannelConfig(ADC1,ch,1,ADC_SampleTime_239Cycles5);
	ADC_SoftwareStartConvCmd(ADC1,ENABLE);
	while(!ADC_GetFlagStatus(ADC1,ADC_FLAG_EOC));
	
	return ADC_GetConversionValue(ADC1);
}

uint16_t Get_Adc_Average(uint8_t ch,uint8_t times)
{
	 uint32_t temp_val = 0;
   uint8_t  t;
    if (times == 0) times = 1;
    for (t = 0; t < times; t++)
        temp_val += Get_Adc(ch);
    return (u16)(temp_val / times);
}

float MQ2_GetPPM(void)
{
	uint16_t adcx=Get_Adc_Average(ADC_Channel_0,30);
	float Vrl=3.3f * adcx /4096.0f;
	Vrl=Vrl * MQ2_DIV;
	
	if(Vrl<0.01f)	Vrl=0.01f;
	if(Vrl>MQ2_VCC)	Vrl	= MQ2_VCC - 0.01f;
	
	float RS = (MQ2_VCC - Vrl)/ Vrl * RL;
	
	if(!R0_Calib)
	{
		R0=RS / powf(CAL_PPM / 613.9f, 1.0f / -2.074f);
		R0_Calib = 1;
	}
	return 614.9f * powf(RS / R0, -2.074f);
}
