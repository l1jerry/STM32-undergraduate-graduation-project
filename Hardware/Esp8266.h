#ifndef __ESP8266_H
#define __ESP8266_H

#define FLOAT			0
#define INT				1
#define BOOL			2
#define STRING		3

#define WIFI_NAME 	"REDMIK"
#define WIFI_PASS 	"wxy1406yyds"
#define OneNetProject_Id		"60X435TpU7"				 //产品ID
#define OneNetUseName_Id	"mytext"							//设备ID
#define OneNetToken		"version=2018-10-31&res=products%2F60X435TpU7%2Fdevices%2Fmytext&et=2078029834&method=md5&sign=wVMuIjki4uVnfenF6V3IZw%3D%3D"	//2035-11-07 14:30:34

extern uint8_t Esp8266_Init_Success;
extern uint8_t Mqtt_Init_Success;
extern uint8_t Mqtt_Publish_Fail;
extern char Usart1_Rx_Tmep[1024];

void Esp8266_Init(void);
uint8_t Esp_WaitReap(char *wait_str,uint16_t timeout_ms);
void Esp_RxMark(void);					//记下"已处理到哪"，等应答时只看之后的新数据
void Esp_RxClear(void);					//彻底清空接收缓存(确认没有待处理指令时才调用)
void Mqtt_Init(void);
void Mqtt_Publish_Data(char *id,uint8_t type,float vlaue,char *str_value);
//void Mqtt_Publish_Data(float temperature,float mq2);
void Mqtt_Sacn_Data(char *id);
uint8_t Mqtt_Get_Data(char *data1,char *data2);
uint8_t Mqtt_Get_Msg(char *key);		//抓取含指定关键字的新报文(会先清空镜像缓存)，如 "/property/set"

uint8_t Esp_Get_MsgId(char *src_buf, char *id_buf, uint16_t buf_size);
void Mqtt_Publish_SetReply(char *msg_id);

void Mqtt_Publish_Json(char *json);		//直接上报一整包JSON(多属性一次上报)

#endif
