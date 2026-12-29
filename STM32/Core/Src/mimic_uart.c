#include "mimic.h"

typedef struct {
    GPIO_TypeDef *de_port;
    uint16_t de_pin;
    uint8_t de_active_high;
    uint8_t configured;
} Mimic_UART_RS485_t;

/* Index: 0 = USART1, 1 = USART6 (USART2 is reserved for host) */
static Mimic_UART_RS485_t uart_rs485_config[2] = {0};

/* ========================== UART HELPERS ================================== */

static UART_HandleTypeDef* Mimic_GetUARTHandle(const char *instance)
{
    if (strcasecmp(instance, "UART1") == 0 || strcasecmp(instance, "USART1") == 0 || strcmp(instance, "1") == 0)
        return &huart1;
    if (strcasecmp(instance, "UART6") == 0 || strcasecmp(instance, "USART6") == 0 || strcmp(instance, "6") == 0)
        return &huart6;
    return NULL;
}

static uint8_t Mimic_GetUARTIndex(const UART_HandleTypeDef *huart)
{
    return (huart == &huart1) ? 0U : 1U;
}

/* ========================== UART COMMANDS ================================= */

void Mimic_CMD_UART_INIT(Mimic_Command_t *cmd)
{
    if (cmd->argc < 2)
    {
        Mimic_SendResponse("Usage: UART_INIT <1|6> <BAUDRATE> [N|E|O] [1|2]\r\n");
        return;
    }

    UART_HandleTypeDef *huart = Mimic_GetUARTHandle(cmd->args[0]);
    if (huart == NULL)
    {
        Mimic_SendResponse("ERROR: Invalid UART (use 1 or 6; USART2 is reserved for host)\r\n");
        return;
    }

    uint32_t baudrate = (uint32_t)strtoul(cmd->args[1], NULL, 10);
    if (baudrate < 300 || baudrate > 3000000)
    {
        Mimic_SendResponse("ERROR: Invalid baudrate (300-3000000)\r\n");
        return;
    }

    huart->Instance = (huart == &huart1) ? USART1 : USART6;
    huart->Init.BaudRate = baudrate;
    huart->Init.WordLength = UART_WORDLENGTH_8B;
    huart->Init.StopBits = UART_STOPBITS_1;
    huart->Init.Parity = UART_PARITY_NONE;
    huart->Init.Mode = UART_MODE_TX_RX;
    huart->Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart->Init.OverSampling = UART_OVERSAMPLING_16;

    if (cmd->argc >= 3)
    {
        if (strcasecmp(cmd->args[2], "E") == 0)
        {
            huart->Init.Parity = UART_PARITY_EVEN;
            huart->Init.WordLength = UART_WORDLENGTH_9B;
        }
        else if (strcasecmp(cmd->args[2], "O") == 0)
        {
            huart->Init.Parity = UART_PARITY_ODD;
            huart->Init.WordLength = UART_WORDLENGTH_9B;
        }
        else if (strcasecmp(cmd->args[2], "N") != 0)
        {
            Mimic_SendResponse("ERROR: Parity must be N, E, or O\r\n");
            return;
        }
    }

    if (cmd->argc >= 4)
    {
        if (strcmp(cmd->args[3], "2") == 0)
            huart->Init.StopBits = UART_STOPBITS_2;
        else if (strcmp(cmd->args[3], "1") != 0)
        {
            Mimic_SendResponse("ERROR: Stop bits must be 1 or 2\r\n");
            return;
        }
    }

    if (HAL_UART_Init(huart) != HAL_OK)
    {
        huart->Instance = NULL;
        Mimic_SendResponse("ERROR: UART init failed\r\n");
        return;
    }

    Mimic_SendResponseF("OK: UART%s initialized at %lu baud\r\n",
                        (huart == &huart1) ? "1" : "6", baudrate);
}

void Mimic_CMD_UART_RS485(Mimic_Command_t *cmd)
{
    if (cmd->argc < 2)
    {
        Mimic_SendResponse("Usage: UART_RS485 <1|6> <DE_PIN> [1|0]\r\n");
        return;
    }

    UART_HandleTypeDef *huart = Mimic_GetUARTHandle(cmd->args[0]);
    if (huart == NULL)
    {
        Mimic_SendResponse("ERROR: Invalid UART (use 1 or 6)\r\n");
        return;
    }

    GPIO_TypeDef *port;
    uint16_t pin;
    if (!Mimic_ParsePin(cmd->args[1], &port, &pin))
    {
        Mimic_SendResponseF("ERROR: Invalid DE pin '%s'\r\n", cmd->args[1]);
        return;
    }

    uint8_t idx = Mimic_GetUARTIndex(huart);
    uart_rs485_config[idx].de_port = port;
    uart_rs485_config[idx].de_pin = pin;
    uart_rs485_config[idx].de_active_high = (cmd->argc >= 3) ? (uint8_t)(atoi(cmd->args[2]) != 0) : 1U;
    uart_rs485_config[idx].configured = 1U;

    Mimic_EnableGPIOClock(port);
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    GPIO_InitStruct.Pin = pin;
    GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(port, &GPIO_InitStruct);

    HAL_GPIO_WritePin(port, pin, uart_rs485_config[idx].de_active_high ? GPIO_PIN_RESET : GPIO_PIN_SET);
    Mimic_SendResponseF("OK: UART%s RS485 DE pin set to %s\r\n",
                        (huart == &huart1) ? "1" : "6", cmd->args[1]);
}

static void Mimic_UART_SetDE(uint8_t idx, uint8_t assert_tx)
{
    if (!uart_rs485_config[idx].configured) return;
    GPIO_PinState level = (assert_tx == uart_rs485_config[idx].de_active_high) ? GPIO_PIN_SET : GPIO_PIN_RESET;
    HAL_GPIO_WritePin(uart_rs485_config[idx].de_port, uart_rs485_config[idx].de_pin, level);
}

void Mimic_CMD_UART_SEND(Mimic_Command_t *cmd)
{
    if (cmd->argc < 2)
    {
        Mimic_SendResponse("Usage: UART_SEND <1|6> <DATA>\r\n");
        return;
    }

    UART_HandleTypeDef *huart = Mimic_GetUARTHandle(cmd->args[0]);
    if (huart == NULL || huart->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: UART not initialized (use UART_INIT 1|6 ...)\r\n");
        return;
    }

    /* Join remaining args safely */
    char data[MIMIC_MAX_CMD_LEN];
    size_t pos = 0;
    data[0] = '\0';
    for (int i = 1; i < cmd->argc && pos < sizeof(data) - 1; i++)
    {
        if (i > 1 && pos < sizeof(data) - 1)
            data[pos++] = ' ';
        size_t arg_len = strlen(cmd->args[i]);
        size_t avail = sizeof(data) - 1 - pos;
        if (arg_len > avail) arg_len = avail;
        memcpy(&data[pos], cmd->args[i], arg_len);
        pos += arg_len;
    }
    data[pos] = '\0';

    /* Interpret \r, \n, \t, \\ escape sequences */
    char output[MIMIC_MAX_CMD_LEN];
    size_t out_idx = 0;
    for (const char *ptr = data; *ptr && out_idx < sizeof(output) - 1; ptr++)
    {
        if (*ptr == '\\' && *(ptr + 1))
        {
            ptr++;
            switch (*ptr)
            {
                case 'n':  output[out_idx++] = '\n'; break;
                case 'r':  output[out_idx++] = '\r'; break;
                case 't':  output[out_idx++] = '\t'; break;
                case '\\': output[out_idx++] = '\\'; break;
                default:   output[out_idx++] = *ptr; break;
            }
        }
        else
        {
            output[out_idx++] = *ptr;
        }
    }

    uint8_t idx = Mimic_GetUARTIndex(huart);
    Mimic_UART_SetDE(idx, 1U);
    HAL_StatusTypeDef status = HAL_UART_Transmit(huart, (uint8_t*)output, (uint16_t)out_idx, 1000);
    if (uart_rs485_config[idx].configured)
    {
        while (__HAL_UART_GET_FLAG(huart, UART_FLAG_TC) == RESET) {}
        Mimic_UART_SetDE(idx, 0U);
    }

    if (status == HAL_OK)
        Mimic_SendResponseF("OK: Sent %u bytes\r\n", (unsigned)out_idx);
    else
        Mimic_SendResponse("ERROR: Transmit failed\r\n");
}

void Mimic_CMD_UART_RECV(Mimic_Command_t *cmd)
{
    if (cmd->argc < 2)
    {
        Mimic_SendResponse("Usage: UART_RECV <1|6> <LENGTH> [TIMEOUT_MS]\r\n");
        return;
    }

    UART_HandleTypeDef *huart = Mimic_GetUARTHandle(cmd->args[0]);
    if (huart == NULL || huart->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: UART not initialized (use UART_INIT 1|6 ...)\r\n");
        return;
    }

    __HAL_UART_CLEAR_OREFLAG(huart);
    __HAL_UART_CLEAR_NEFLAG(huart);
    __HAL_UART_CLEAR_FEFLAG(huart);

    uint16_t length = (uint16_t)atoi(cmd->args[1]);
    if (length == 0 || length > 64)
    {
        Mimic_SendResponse("ERROR: Length must be 1-64\r\n");
        return;
    }

    uint32_t timeout = (cmd->argc >= 3) ? (uint32_t)strtoul(cmd->args[2], NULL, 10) : 1000U;

    uint8_t buffer[65] = {0};
    uint16_t rx_count = 0;
    uint32_t start_time = HAL_GetTick();

    while (rx_count < length && (HAL_GetTick() - start_time) < timeout)
    {
        uint8_t byte = 0;
        if (HAL_UART_Receive(huart, &byte, 1, 10) == HAL_OK)
        {
            buffer[rx_count++] = byte;
        }
    }

    if (rx_count > 0)
    {
        Mimic_SendResponseF("OK: Received %u bytes: ", rx_count);
        for (uint16_t i = 0; i < rx_count; i++)
        {
            Mimic_SendResponseF("%02X ", buffer[i]);
        }
        Mimic_SendResponse("\r\n");
    }
    else
    {
        Mimic_SendResponse("TIMEOUT: No data received\r\n");
    }
}

void Mimic_CMD_UART_STATUS(Mimic_Command_t *cmd)
{
    Mimic_SendResponse("UART Status:\r\n");
    Mimic_SendResponseF("  UART2 (Host): %lu baud (PA2/PA3, ACTIVE)\r\n", MIMIC_HOST_UART.Init.BaudRate);

    if (huart1.Instance != NULL)
        Mimic_SendResponseF("  UART1: %lu baud (PA9/PA10)\r\n", huart1.Init.BaudRate);
    else
        Mimic_SendResponse("  UART1: Not initialized (PA9/PA10)\r\n");

    if (huart6.Instance != NULL)
        Mimic_SendResponseF("  UART6: %lu baud (PA11/PA12)\r\n", huart6.Init.BaudRate);
    else
        Mimic_SendResponse("  UART6: Not initialized (PA11/PA12)\r\n");
}

void Mimic_CMD_UART_TEST(Mimic_Command_t *cmd)
{
    if (cmd->argc < 1)
    {
        Mimic_SendResponse("Usage: UART_TEST <1|6> (requires TX->RX loopback wire)\r\n");
        return;
    }

    UART_HandleTypeDef *huart = Mimic_GetUARTHandle(cmd->args[0]);
    if (huart == NULL || huart->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: UART not initialized\r\n");
        return;
    }

    static const char *test_msg = "MIMIC_LOOPBACK_TEST";
    uint8_t rx_buf[32] = {0};
    uint16_t len = (uint16_t)strlen(test_msg);

    if (HAL_UART_Transmit(huart, (uint8_t*)test_msg, len, 100) != HAL_OK)
    {
        Mimic_SendResponse("ERROR: TX failed\r\n");
        return;
    }

    HAL_StatusTypeDef rx_status = HAL_UART_Receive(huart, rx_buf, len, 500);
    if (rx_status == HAL_OK && memcmp(test_msg, rx_buf, len) == 0)
        Mimic_SendResponse("OK: Loopback PASS\r\n");
    else if (rx_status == HAL_TIMEOUT)
        Mimic_SendResponse("ERROR: Loopback TIMEOUT (check TX->RX wire)\r\n");
    else
        Mimic_SendResponse("ERROR: Loopback FAIL (data mismatch)\r\n");
}

void Mimic_CMD_UART_POLL(Mimic_Command_t *cmd)
{
    if (cmd->argc < 3)
    {
        Mimic_SendResponse("Usage: UART_POLL <1|6> <MESSAGE> <COUNT> [DELAY_MS]\r\n");
        return;
    }

    UART_HandleTypeDef *huart = Mimic_GetUARTHandle(cmd->args[0]);
    if (huart == NULL || huart->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: UART not initialized\r\n");
        return;
    }

    long count = strtol(cmd->args[2], NULL, 10);
    if (count < 1 || count > 1000)
    {
        Mimic_SendResponse("ERROR: Count must be 1-1000\r\n");
        return;
    }

    uint32_t delay_ms = (cmd->argc >= 4) ? (uint32_t)strtoul(cmd->args[3], NULL, 10) : 500U;

    char tx_buf[MIMIC_MAX_ARG_LEN + 3];
    int n = snprintf(tx_buf, sizeof(tx_buf), "%s\r\n", cmd->args[1]);
    if (n <= 0)
    {
        Mimic_SendResponse("ERROR: Invalid message\r\n");
        return;
    }
    uint16_t len = (uint16_t)((size_t)n < sizeof(tx_buf) ? (size_t)n : sizeof(tx_buf) - 1);

    uint8_t idx = Mimic_GetUARTIndex(huart);
    long sent = 0;
    for (; sent < count; sent++)
    {
        Mimic_UART_SetDE(idx, 1U);
        HAL_StatusTypeDef st = HAL_UART_Transmit(huart, (uint8_t*)tx_buf, len, 200);
        if (uart_rs485_config[idx].configured)
        {
            while (__HAL_UART_GET_FLAG(huart, UART_FLAG_TC) == RESET) {}
            Mimic_UART_SetDE(idx, 0U);
        }
        if (st != HAL_OK)
        {
            Mimic_SendResponseF("ERROR: Transmit failed after %ld messages\r\n", sent);
            return;
        }
        if (sent + 1 < count)
        {
            HAL_Delay(delay_ms);
        }
    }

    Mimic_SendResponseF("OK: Sent %ld messages\r\n", sent);
}
