/**
  ******************************************************************************
  * @file    mimic.h
  * @brief   Mimic Command Interface Header (STM32F411CEU6 BlackPill)
  ******************************************************************************
  *
  * Supported Commands:
  *   GPIO:   PIN_STATUS, PIN_SET_OUT, PIN_SET_IN, PIN_HIGH, PIN_LOW,
  *           PIN_READ, PIN_TOGGLE, PIN_MODE
  *   UART:   UART_INIT, UART_SEND, UART_RECV, UART_STATUS, UART_TEST,
  *           UART_RS485, UART_POLL  (USART1: PA9/PA10, USART6: PA11/PA12)
  *   SPI:    SPI_INIT, SPI_SEND, SPI_RECV, SPI_TRANSFER, SPI_CS, SPI_STATUS
  *           (SPI1-3 master; SPI1 interrupt-driven register-map slave)
  *   I2C:    I2C_INIT, I2C_SCAN, I2C_WRITE, I2C_READ, I2C_WRITE_READ,
  *           I2C_STATUS  (I2C1-3 master and interrupt-driven slave)
  *   Shadow: REG_SET, REG_DATA, REG_GET (per-bus, per-instance 256-byte maps)
  *   System: HELP, VERSION, STATUS, RESET
  *
  * Host Interface: USART2 (PA2 TX / PA3 RX) at 115200 8N1
  *
  ******************************************************************************
  */

#ifndef __MIMIC_H__
#define __MIMIC_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ========================== CONFIGURATION ================================= */

#define MIMIC_VERSION           "1.1.0"
#define MIMIC_MAX_CMD_LEN       256
#define MIMIC_MAX_ARGS          8
#define MIMIC_MAX_ARG_LEN       128
#define MIMIC_REG_MAP_SIZE      256

#define MIMIC_I2C_COUNT         3
#define MIMIC_SPI_COUNT         3

/* Host UART (reserved for command interface: PA2 TX / PA3 RX) */
#define MIMIC_HOST_UART         huart2
#define MIMIC_HOST_BAUDRATE     115200

/* ========================== DATA STRUCTURES =============================== */

/* Command parser state */
typedef struct {
    char cmd_buffer[MIMIC_MAX_CMD_LEN];
    uint16_t cmd_index;
} Mimic_CmdState_t;

/* Parsed command structure */
typedef struct {
    char command[MIMIC_MAX_ARG_LEN];
    char args[MIMIC_MAX_ARGS][MIMIC_MAX_ARG_LEN];
    uint8_t argc;
} Mimic_Command_t;

/* GPIO Port mapping */
typedef struct {
    char name;
    GPIO_TypeDef *port;
} Mimic_PortMap_t;

/* SPI CS pin tracking */
typedef struct {
    GPIO_TypeDef *port;
    uint16_t pin;
    uint8_t configured;
} Mimic_SPI_CS_t;

/* I2C mode tracking */
typedef struct {
    uint8_t is_slave;  /* 0 = Master, 1 = Slave */
} Mimic_I2C_State_t;

/* ========================== EXTERN VARIABLES ============================== */

extern UART_HandleTypeDef huart1;
extern UART_HandleTypeDef huart2;
extern UART_HandleTypeDef huart6;

extern SPI_HandleTypeDef hspi1;
extern SPI_HandleTypeDef hspi2;
extern SPI_HandleTypeDef hspi3;

extern I2C_HandleTypeDef hi2c1;
extern I2C_HandleTypeDef hi2c2;
extern I2C_HandleTypeDef hi2c3;

extern uint8_t i2c_register_map[MIMIC_I2C_COUNT][MIMIC_REG_MAP_SIZE];
extern uint8_t spi_register_map[MIMIC_SPI_COUNT][MIMIC_REG_MAP_SIZE];
extern Mimic_CmdState_t mimic_state;

/* ========================== FUNCTION PROTOTYPES =========================== */

/* Core Functions */
void Mimic_Init(void);
void Mimic_Process(void);
void Mimic_SPI_Sync(void);
void Mimic_SendResponse(const char *response);
void Mimic_SendResponseF(const char *format, ...);
uint8_t Mimic_RxAvailable(void);

/* Command Processing */
void Mimic_ProcessCommand(const char *cmd_line);
uint8_t Mimic_ParseCommand(const char *cmd_line, Mimic_Command_t *cmd);

/* GPIO Commands */
void Mimic_CMD_PIN_STATUS(Mimic_Command_t *cmd);
void Mimic_CMD_PIN_SET_OUT(Mimic_Command_t *cmd);
void Mimic_CMD_PIN_SET_IN(Mimic_Command_t *cmd);
void Mimic_CMD_PIN_HIGH(Mimic_Command_t *cmd);
void Mimic_CMD_PIN_LOW(Mimic_Command_t *cmd);
void Mimic_CMD_PIN_READ(Mimic_Command_t *cmd);
void Mimic_CMD_PIN_TOGGLE(Mimic_Command_t *cmd);
void Mimic_CMD_PIN_MODE(Mimic_Command_t *cmd);

/* UART Commands */
void Mimic_CMD_UART_INIT(Mimic_Command_t *cmd);
void Mimic_CMD_UART_SEND(Mimic_Command_t *cmd);
void Mimic_CMD_UART_RECV(Mimic_Command_t *cmd);
void Mimic_CMD_UART_STATUS(Mimic_Command_t *cmd);
void Mimic_CMD_UART_TEST(Mimic_Command_t *cmd);
void Mimic_CMD_UART_RS485(Mimic_Command_t *cmd);
void Mimic_CMD_UART_POLL(Mimic_Command_t *cmd);

/* SPI Commands */
void Mimic_CMD_SPI_INIT(Mimic_Command_t *cmd);
void Mimic_CMD_SPI_SEND(Mimic_Command_t *cmd);
void Mimic_CMD_SPI_RECV(Mimic_Command_t *cmd);
void Mimic_CMD_SPI_TRANSFER(Mimic_Command_t *cmd);
void Mimic_CMD_SPI_CS(Mimic_Command_t *cmd);
void Mimic_CMD_SPI_STATUS(Mimic_Command_t *cmd);

/* I2C Commands */
void Mimic_CMD_I2C_INIT(Mimic_Command_t *cmd);
void Mimic_CMD_I2C_SCAN(Mimic_Command_t *cmd);
void Mimic_CMD_I2C_WRITE(Mimic_Command_t *cmd);
void Mimic_CMD_I2C_READ(Mimic_Command_t *cmd);
void Mimic_CMD_I2C_WRITE_READ(Mimic_Command_t *cmd);
void Mimic_CMD_I2C_STATUS(Mimic_Command_t *cmd);

/* Generic Shadow Register Map Commands */
void Mimic_CMD_REG_SET(Mimic_Command_t *cmd);
void Mimic_CMD_REG_DATA(Mimic_Command_t *cmd);
void Mimic_CMD_REG_GET(Mimic_Command_t *cmd);

/* System Commands */
void Mimic_CMD_HELP(Mimic_Command_t *cmd);
void Mimic_CMD_VERSION(Mimic_Command_t *cmd);
void Mimic_CMD_STATUS(Mimic_Command_t *cmd);
void Mimic_CMD_RESET(Mimic_Command_t *cmd);

/* Helper Functions */
GPIO_TypeDef* Mimic_GetPort(char port_char);
uint16_t Mimic_GetPin(uint8_t pin_num);
void Mimic_EnableGPIOClock(GPIO_TypeDef *port);
uint16_t Mimic_ParseHexData(const char *hex_str, uint8_t *data, uint16_t max_len);
uint8_t Mimic_ParsePin(const char *pin_str, GPIO_TypeDef **port, uint16_t *pin);

#ifdef __cplusplus
}
#endif

#endif /* __MIMIC_H__ */
