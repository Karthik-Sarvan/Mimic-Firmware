#include "mimic.h"

/* ========================== SYSTEM COMMANDS =============================== */

void Mimic_CMD_HELP(Mimic_Command_t *cmd)
{
    Mimic_SendResponse("\r\n=== MIMIC Command Reference ===\r\n\r\n");

    Mimic_SendResponse("[GPIO Commands]\r\n");
    Mimic_SendResponse("  PIN_STATUS <PIN>                       (alias: PS)\r\n");
    Mimic_SendResponse("  PIN_SET_OUT <PIN>                      (alias: PSO)\r\n");
    Mimic_SendResponse("  PIN_SET_IN <PIN> [UP|DOWN|NONE]        (alias: PSI)\r\n");
    Mimic_SendResponse("  PIN_HIGH <PIN>                         (alias: PH)\r\n");
    Mimic_SendResponse("  PIN_LOW <PIN>                          (alias: PL)\r\n");
    Mimic_SendResponse("  PIN_READ <PIN>                         (alias: PR)\r\n");
    Mimic_SendResponse("  PIN_TOGGLE <PIN>                       (alias: PT)\r\n");
    Mimic_SendResponse("  PIN_MODE <PIN> <IN|OUT|AF|AN>          (alias: PM)\r\n\r\n");

    Mimic_SendResponse("[UART Commands (USART2 reserved for host)]\r\n");
    Mimic_SendResponse("  UART_INIT <1|6> <BAUD> [N|E|O] [1|2]   (alias: UI)\r\n");
    Mimic_SendResponse("  UART_SEND <1|6> <DATA>                 (alias: US)\r\n");
    Mimic_SendResponse("  UART_RECV <1|6> <LEN> [TIMEOUT_MS]     (alias: UR)\r\n");
    Mimic_SendResponse("  UART_POLL <1|6> <MSG> <COUNT> [MS]     (alias: UP)\r\n");
    Mimic_SendResponse("  UART_RS485 <1|6> <DE_PIN> [1|0]\r\n");
    Mimic_SendResponse("  UART_TEST <1|6>\r\n");
    Mimic_SendResponse("  UART_STATUS\r\n\r\n");

    Mimic_SendResponse("[SPI Commands (1-3 master; 1 register-map slave)]\r\n");
    Mimic_SendResponse("  SPI_INIT <1-3> <MASTER|SLAVE> <SPEED> [CPOL] [CPHA] [8|16] [MSB|LSB] [CS_PIN] (SI)\r\n");
    Mimic_SendResponse("  SPI_SEND <1-3> <HEX>                   (alias: SS)\r\n");
    Mimic_SendResponse("  SPI_RECV <1-3> <LEN> [TIMEOUT_MS]      (alias: SR)\r\n");
    Mimic_SendResponse("  SPI_TRANSFER <1-3> <HEX>               (alias: ST)\r\n");
    Mimic_SendResponse("  SPI_CS <PIN> <HIGH|LOW>                (alias: SCS)\r\n");
    Mimic_SendResponse("  SPI_STATUS\r\n\r\n");

    Mimic_SendResponse("[I2C Commands (1-3 master or slave)]\r\n");
    Mimic_SendResponse("  I2C_INIT <1-3> <MASTER|SLAVE> <SPEED|HEX_ADDR> (II)\r\n");
    Mimic_SendResponse("  I2C_SCAN <1-3>                         (alias: IS)\r\n");
    Mimic_SendResponse("  I2C_WRITE <1-3> <HEX_ADDR> <HEX>       (alias: IW)\r\n");
    Mimic_SendResponse("  I2C_READ <1-3> <HEX_ADDR> <LEN>        (alias: IR)\r\n");
    Mimic_SendResponse("  I2C_WRITE_READ <1-3> <ADDR> <HEX> <LEN> (alias: IWR)\r\n");
    Mimic_SendResponse("  I2C_STATUS\r\n\r\n");

    Mimic_SendResponse("[Shadow Register Maps (for slave emulation)]\r\n");
    Mimic_SendResponse("  REG_SET <I2C|SPI> <INST> <REG> <VAL>   (alias: RS)\r\n");
    Mimic_SendResponse("  REG_DATA <I2C|SPI> <INST> <REG> <HEX>  (alias: RD)\r\n");
    Mimic_SendResponse("  REG_GET <I2C|SPI> <INST> <REG> [LEN]   (alias: RG)\r\n\r\n");

    Mimic_SendResponse("[System Commands]\r\n");
    Mimic_SendResponse("  HELP | ?   VERSION | VER   STATUS   RESET\r\n\r\n");
}

void Mimic_CMD_VERSION(Mimic_Command_t *cmd)
{
    Mimic_SendResponseF("MIMIC Firmware v%s\r\n", MIMIC_VERSION);
    Mimic_SendResponse("Target: STM32F411CEU6 BlackPill\r\n");
    Mimic_SendResponse("Host: USART2 (PA2 TX / PA3 RX)\r\n");
    Mimic_SendResponseF("Built: %s %s\r\n", __DATE__, __TIME__);
}

void Mimic_CMD_STATUS(Mimic_Command_t *cmd)
{
    Mimic_SendResponse("\r\n=== System Status ===\r\n");
    Mimic_SendResponseF("Uptime: %lu ms\r\n", HAL_GetTick());
    Mimic_SendResponseF("Host UART: USART2 @ %lu baud\r\n", MIMIC_HOST_UART.Init.BaudRate);

    Mimic_SendResponse("GPIO Clocks Enabled:");
    if (RCC->AHB1ENR & RCC_AHB1ENR_GPIOAEN) Mimic_SendResponse(" GPIOA");
    if (RCC->AHB1ENR & RCC_AHB1ENR_GPIOBEN) Mimic_SendResponse(" GPIOB");
    if (RCC->AHB1ENR & RCC_AHB1ENR_GPIOCEN) Mimic_SendResponse(" GPIOC");
    if (RCC->AHB1ENR & RCC_AHB1ENR_GPIOHEN) Mimic_SendResponse(" GPIOH");
    Mimic_SendResponse("\r\n");
}

void Mimic_CMD_RESET(Mimic_Command_t *cmd)
{
    Mimic_SendResponse("Resetting...\r\n");
    HAL_Delay(100);
    NVIC_SystemReset();
}
