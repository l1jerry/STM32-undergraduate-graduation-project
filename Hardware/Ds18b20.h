#ifndef __DS18B20_H
#define __DS18B20_H

#define DS18B20_PIN_PORT 		GPIOA
#define DS18B20_PIN					GPIO_Pin_1

#define DS18B20_MAX					2			//一条总线上最多挂几路温度探头(现在只用了1路)

extern uint8_t Ds18b20_Count;									//实际搜索到的探头数量(0表示一个都没找到)
extern uint8_t Ds18b20_Rom[DS18B20_MAX][8];		//每个探头的64位ROM编码(前7字节+CRC)

void Ds18b20_Init(void);
u8 Ds18b20_Reset(void);
void Ds18b20_WriteBit(uint8_t bit);
uint8_t Ds18b20_ReadBit(void);
void Ds18b20_WriteByte(uint8_t byte);
uint8_t Ds18b20_ReadByte(void);

//单探头：总线上只挂一个传感器时用这个，内部走 SKIP ROM(0xCC)，不用先读 ROM 编码
float Ds18B20_ReadTemperature(void);

//多探头接口(现在没用上，以后要在一根总线上再加探头可以直接拿来用)：
//  Ds18b20_Search()         上电搜索一次，把 ROM 编码存进 Ds18b20_Rom
//  Ds18b20_StartConvert()   让所有探头同时开始转换(只等一次 750ms)
//  Ds18b20_ReadTempByIndex()按序号取某个探头的温度
uint8_t Ds18b20_Search(void);
void Ds18b20_StartConvert(void);
float Ds18b20_ReadTempByIndex(uint8_t index);

#endif
