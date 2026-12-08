#ifndef BSP_MY_BOOTLOADER_H
#define BSP_MY_BOOTLOADER_H

#include "usart.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "main.h"

#define RX_BUFFER_SIZE 256 //接收缓冲区大小
#define RX_BUFFER_COUNT 3  //三缓冲区存储数据，1块在收 + 1块待处理 + 1块正在处理
#define APP_FLASH_ADDRESS 0x08008000 //应用程序起始地址
#define APP_FLASH_END_ADDRESS 0x08018000 //应用程序结束地址（下一页的起点）
#define APP_FINAL_END 0x08018000 //【修改5】最后一个可擦页的下一页起点（数值同 APP_FLASH_END_ADDRESS，单独命名以免改错）
#define Stack_Start_Address 0x20000000 //栈起始地址
extern uint8_t rx_buffer[RX_BUFFER_COUNT][RX_BUFFER_SIZE];//接收缓冲区
extern uint16_t rx_Data_Length; //接收数据长度
extern uint32_t rx_Data_Total_Length; //接收数据总长度（uint32_t，避免 >64KB 溢出）
extern uint8_t rx_Data_Byte;//接收数据字节
extern uint32_t flash_write_offset; //flash写入偏移量（uint32_t，避免 >64KB 溢出）
// extern uint8_t erase_flag ; //擦除标志位,0表示未擦除，1表示已擦除
extern uint32_t erase_page_address ; //需要擦除的页地址
extern uint32_t erase_End_Page; //【修改5】本帧需要擦到的最后一页（页基址，包含）
extern uint8_t last_Byte_Flag ; //最后一个字节标志位
extern uint8_t last_Byte_Data ; //最后一个字节数据
extern uint16_t Half_word_Data ; //接收到后拼接的半字数据

/*主函数调用函数的标志位*/
extern volatile uint8_t flash_write_without_last_flag; // 写入flash时，处理上一次接收的最后一个字节和本次接收的数据标志位
extern volatile uint8_t flash_write_with_last_flag;    // 写入flash时，处理上一次接收的最后一个字节和本次接收的数据标志位
extern volatile uint8_t flash_erase_flag;              // 擦除flash标志位
extern volatile uint8_t flash_write_nohalfword_flag;    // 长度凑不成整数个半字，最后一个字节暂存，下一帧再写入flash标志位
extern volatile uint8_t rx_frame_busy;                 // 【修改7】主循环正在使用 rx_buffer[0]，此时到达的帧丢弃


void My_Bootloader_Init(void);
void My_Bootloader_JumpToApp(void);//跳转到应用程序


/*主函数调用的flash操作函数*/
void flash_erase_check(void) ;// 遍历接收到的数据判断当前页是否需要擦除

void flash_erase(void) ;// 擦除flash

void flash_wirte_with_last(void) ;// 写入flash时，处理上一次接收的最后一个字节和本次接收的数据

void flash_write_without_last(void);// 写入flash时，处理上一次接收没有多余字节的情况

void flash_write_nohalfword(void);// 长度凑不成整数个半字，最后一个字节暂存，下一帧再写入flash

#endif 
