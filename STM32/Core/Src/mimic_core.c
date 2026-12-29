/**
  ******************************************************************************
  * @file    mimic_core.c
  * @brief   Mimic Command Interface Core Loop & Parser
  ******************************************************************************
  */

#include "mimic.h"
#include "usart.h"

/* ========================== PRIVATE VARIABLES ============================= */

Mimic_CmdState_t mimic_state;

/* Interrupt-based host UART RX */
static volatile uint8_t rx_byte;

#define RX_BUFFER_SIZE 512
static volatile uint8_t rx_buffer[RX_BUFFER_SIZE];
static volatile uint16_t rx_head = 0;
static volatile uint16_t rx_tail = 0;

/* ========================== HOST UART RX ================================== */

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &MIMIC_HOST_UART)
    {
        uint16_t next_head = (uint16_t)((rx_head + 1U) % RX_BUFFER_SIZE);
        if (next_head != rx_tail)
        {
            rx_buffer[rx_head] = rx_byte;
            rx_head = next_head;
        }
        HAL_UART_Receive_IT(&MIMIC_HOST_UART, (uint8_t*)&rx_byte, 1);
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart == &MIMIC_HOST_UART)
    {
        __HAL_UART_CLEAR_OREFLAG(huart);
        __HAL_UART_CLEAR_NEFLAG(huart);
        __HAL_UART_CLEAR_FEFLAG(huart);
        HAL_UART_Receive_IT(&MIMIC_HOST_UART, (uint8_t*)&rx_byte, 1);
    }
}

uint8_t Mimic_RxAvailable(void)
{
    return (rx_head != rx_tail);
}

static uint8_t Mimic_RxGet(void)
{
    if (rx_head == rx_tail) return 0;
    uint8_t data = rx_buffer[rx_tail];
    rx_tail = (uint16_t)((rx_tail + 1U) % RX_BUFFER_SIZE);
    return data;
}

/* ========================== CORE FUNCTIONS ================================ */

void Mimic_Init(void)
{
    memset(&mimic_state, 0, sizeof(mimic_state));
    memset(i2c_register_map, 0, sizeof(i2c_register_map));
    memset(spi_register_map, 0, sizeof(spi_register_map));

    /* Start interrupt-based reception on host UART */
    HAL_UART_Receive_IT(&MIMIC_HOST_UART, (uint8_t*)&rx_byte, 1);

    Mimic_SendResponse("\r\nMIMIC Firmware v" MIMIC_VERSION " ready\r\n> ");
}

void Mimic_Process(void)
{
    while (Mimic_RxAvailable())
    {
        uint8_t rx = Mimic_RxGet();

        if (rx == '\r' || rx == '\n')
        {
            if (mimic_state.cmd_index > 0)
            {
                Mimic_SendResponse("\r\n");
                mimic_state.cmd_buffer[mimic_state.cmd_index] = '\0';
                Mimic_ProcessCommand(mimic_state.cmd_buffer);
                mimic_state.cmd_index = 0;
                Mimic_SendResponse("> ");
            }
        }
        else if (rx == '\b' || rx == 127)
        {
            if (mimic_state.cmd_index > 0)
            {
                mimic_state.cmd_index--;
                Mimic_SendResponse(" \b");
            }
        }
        else if (rx >= 32 && rx < 127)
        {
            if (mimic_state.cmd_index < MIMIC_MAX_CMD_LEN - 1)
            {
                mimic_state.cmd_buffer[mimic_state.cmd_index++] = (char)rx;
            }
        }
    }

    Mimic_SPI_Sync();
}

void Mimic_SendResponse(const char *response)
{
    if (response == NULL) return;
    size_t len = strlen(response);
    if (len == 0) return;
    HAL_UART_Transmit(&MIMIC_HOST_UART, (uint8_t*)response, (uint16_t)len, 100);
}

void Mimic_SendResponseF(const char *format, ...)
{
    char buffer[MIMIC_MAX_CMD_LEN];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    Mimic_SendResponse(buffer);
}

/* ========================== COMMAND PARSER ================================ */

/**
  * @brief  Parse command line into command + args (supports double-quoted args)
  */
uint8_t Mimic_ParseCommand(const char *cmd_line, Mimic_Command_t *cmd)
{
    memset(cmd, 0, sizeof(Mimic_Command_t));
    if (cmd_line == NULL) return 0;

    const char *p = cmd_line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') return 0;

    /* Extract and uppercase command token */
    uint16_t len = 0;
    while (*p && *p != ' ' && *p != '\t' && len < MIMIC_MAX_ARG_LEN - 1)
    {
        cmd->command[len++] = (char)toupper((unsigned char)*p++);
    }
    cmd->command[len] = '\0';
    while (*p && *p != ' ' && *p != '\t') p++;

    /* Extract arguments */
    while (*p && cmd->argc < MIMIC_MAX_ARGS)
    {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;

        uint8_t quoted = 0;
        if (*p == '"')
        {
            quoted = 1;
            p++;
        }

        len = 0;
        while (*p && len < MIMIC_MAX_ARG_LEN - 1)
        {
            if (quoted)
            {
                if (*p == '"')
                {
                    p++;
                    break;
                }
            }
            else if (*p == ' ' || *p == '\t')
            {
                break;
            }
            cmd->args[cmd->argc][len++] = *p++;
        }
        cmd->args[cmd->argc][len] = '\0';

        /* Skip remainder of overlong token */
        if (quoted)
        {
            while (*p && *p != '"') p++;
            if (*p == '"') p++;
        }
        else
        {
            while (*p && *p != ' ' && *p != '\t') p++;
        }

        cmd->argc++;
    }

    return 1;
}

typedef struct {
    const char *name;
    const char *alias;
    void (*handler)(Mimic_Command_t *cmd);
} Mimic_CmdEntry_t;

static const Mimic_CmdEntry_t cmd_table[] = {
    /* GPIO */
    {"PIN_STATUS",     "PS",  Mimic_CMD_PIN_STATUS},
    {"PIN_SET_OUT",    "PSO", Mimic_CMD_PIN_SET_OUT},
    {"PIN_SET_IN",     "PSI", Mimic_CMD_PIN_SET_IN},
    {"PIN_HIGH",       "PH",  Mimic_CMD_PIN_HIGH},
    {"PIN_LOW",        "PL",  Mimic_CMD_PIN_LOW},
    {"PIN_READ",       "PR",  Mimic_CMD_PIN_READ},
    {"PIN_TOGGLE",     "PT",  Mimic_CMD_PIN_TOGGLE},
    {"PIN_MODE",       "PM",  Mimic_CMD_PIN_MODE},
    /* UART */
    {"UART_INIT",      "UI",  Mimic_CMD_UART_INIT},
    {"UART_SEND",      "US",  Mimic_CMD_UART_SEND},
    {"UART_RECV",      "UR",  Mimic_CMD_UART_RECV},
    {"UART_STATUS",    NULL,  Mimic_CMD_UART_STATUS},
    {"UART_TEST",      NULL,  Mimic_CMD_UART_TEST},
    {"UART_RS485",     NULL,  Mimic_CMD_UART_RS485},
    {"UART_POLL",      "UP",  Mimic_CMD_UART_POLL},
    /* SPI */
    {"SPI_INIT",       "SI",  Mimic_CMD_SPI_INIT},
    {"SPI_SEND",       "SS",  Mimic_CMD_SPI_SEND},
    {"SPI_RECV",       "SR",  Mimic_CMD_SPI_RECV},
    {"SPI_TRANSFER",   "ST",  Mimic_CMD_SPI_TRANSFER},
    {"SPI_CS",         "SCS", Mimic_CMD_SPI_CS},
    {"SPI_STATUS",     NULL,  Mimic_CMD_SPI_STATUS},
    /* I2C */
    {"I2C_INIT",       "II",  Mimic_CMD_I2C_INIT},
    {"I2C_SCAN",       "IS",  Mimic_CMD_I2C_SCAN},
    {"I2C_WRITE",      "IW",  Mimic_CMD_I2C_WRITE},
    {"I2C_READ",       "IR",  Mimic_CMD_I2C_READ},
    {"I2C_WRITE_READ", "IWR", Mimic_CMD_I2C_WRITE_READ},
    {"I2C_STATUS",     NULL,  Mimic_CMD_I2C_STATUS},
    /* Generic Shadow Register Maps */
    {"REG_SET",        "RS",  Mimic_CMD_REG_SET},
    {"REG_DATA",       "RD",  Mimic_CMD_REG_DATA},
    {"REG_GET",        "RG",  Mimic_CMD_REG_GET},
    /* System */
    {"HELP",           "?",   Mimic_CMD_HELP},
    {"VERSION",        "VER", Mimic_CMD_VERSION},
    {"STATUS",         NULL,  Mimic_CMD_STATUS},
    {"RESET",          NULL,  Mimic_CMD_RESET},
};

void Mimic_ProcessCommand(const char *cmd_line)
{
    Mimic_Command_t cmd;

    if (!Mimic_ParseCommand(cmd_line, &cmd) || cmd.command[0] == '\0')
    {
        return;
    }

    size_t count = sizeof(cmd_table) / sizeof(cmd_table[0]);
    for (size_t i = 0; i < count; i++)
    {
        if (strcmp(cmd.command, cmd_table[i].name) == 0 ||
            (cmd_table[i].alias != NULL && strcmp(cmd.command, cmd_table[i].alias) == 0))
        {
            cmd_table[i].handler(&cmd);
            return;
        }
    }

    Mimic_SendResponseF("ERROR: Unknown command '%s'\r\n", cmd.command);
}
