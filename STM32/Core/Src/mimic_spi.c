#include "mimic.h"

SPI_HandleTypeDef hspi1;
SPI_HandleTypeDef hspi2;
SPI_HandleTypeDef hspi3;

static Mimic_SPI_CS_t spi_cs_pins[MIMIC_SPI_COUNT] = {0};

/* Per-instance 256-byte shadow register maps (generic, sensor-agnostic) */
uint8_t spi_register_map[MIMIC_SPI_COUNT][MIMIC_REG_MAP_SIZE] = {0};

/* SPI1 interrupt-driven register-map slave state */
static uint8_t spi1_tx_buf = 0;
static uint8_t spi1_rx_buf = 0;
static volatile uint8_t spi1_reg_addr = 0;
static volatile uint8_t spi1_expect_data = 0;
static volatile uint8_t spi1_is_write = 0;
static volatile uint8_t spi1_slave_active = 0;

/* ========================== SPI HELPERS =================================== */

static int Mimic_GetSPIIndex(const SPI_HandleTypeDef *hspi)
{
    if (hspi == &hspi1) return 0;
    if (hspi == &hspi2) return 1;
    if (hspi == &hspi3) return 2;
    return -1;
}

static SPI_HandleTypeDef* Mimic_GetSPIHandle(const char *instance)
{
    if (strcmp(instance, "1") == 0 || strcasecmp(instance, "SPI1") == 0) return &hspi1;
    if (strcmp(instance, "2") == 0 || strcasecmp(instance, "SPI2") == 0) return &hspi2;
    if (strcmp(instance, "3") == 0 || strcasecmp(instance, "SPI3") == 0) return &hspi3;
    return NULL;
}

static void Mimic_ConfigureSPIGPIO(SPI_TypeDef *instance, uint8_t hard_nss)
{
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;

    if (instance == SPI1)
    {
        /* SPI1: PA5 (SCK), PA6 (MISO), PA7 (MOSI), optional PA4 (NSS) */
        __HAL_RCC_GPIOA_CLK_ENABLE();
        GPIO_InitStruct.Pin = GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7 | (hard_nss ? GPIO_PIN_4 : 0U);
        GPIO_InitStruct.Alternate = GPIO_AF5_SPI1;
        HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
    }
    else if (instance == SPI2)
    {
        /* SPI2: PB13 (SCK), PB14 (MISO), PB15 (MOSI) */
        __HAL_RCC_GPIOB_CLK_ENABLE();
        GPIO_InitStruct.Pin = GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
        GPIO_InitStruct.Alternate = GPIO_AF5_SPI2;
        HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);
    }
    else if (instance == SPI3)
    {
        /* SPI3: PB3 (SCK), PB4 (MISO), PB5 (MOSI) */
        __HAL_RCC_GPIOB_CLK_ENABLE();
        GPIO_InitStruct.Pin = GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5;
        GPIO_InitStruct.Alternate = GPIO_AF6_SPI3;
        HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);
    }
}

static uint32_t Mimic_SelectSPIPrescaler(uint32_t pclk, uint32_t target_hz)
{
    static const uint32_t prescalers[] = {
        SPI_BAUDRATEPRESCALER_2,
        SPI_BAUDRATEPRESCALER_4,
        SPI_BAUDRATEPRESCALER_8,
        SPI_BAUDRATEPRESCALER_16,
        SPI_BAUDRATEPRESCALER_32,
        SPI_BAUDRATEPRESCALER_64,
        SPI_BAUDRATEPRESCALER_128,
        SPI_BAUDRATEPRESCALER_256
    };
    for (uint32_t i = 0; i < 8; i++)
    {
        uint32_t div = 2U << i;
        if ((pclk / div) <= target_hz)
        {
            return prescalers[i];
        }
    }
    return SPI_BAUDRATEPRESCALER_256;
}

static void Mimic_SPI1_EnableCSInterrupt(void)
{
    __HAL_RCC_SYSCFG_CLK_ENABLE();
    /* Route EXTI4 to PA4 */
    SYSCFG->EXTICR[1] &= ~SYSCFG_EXTICR2_EXTI4;
    EXTI->IMR |= EXTI_IMR_MR4;
    EXTI->FTSR |= EXTI_FTSR_TR4;
    EXTI->RTSR &= ~EXTI_RTSR_TR4;
    HAL_NVIC_SetPriority(EXTI4_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(EXTI4_IRQn);
}

static void Mimic_SPI_SetCS(uint8_t spi_idx, GPIO_PinState state)
{
    if (spi_cs_pins[spi_idx].configured)
    {
        HAL_GPIO_WritePin(spi_cs_pins[spi_idx].port, spi_cs_pins[spi_idx].pin, state);
    }
}

/* ========================== SPI COMMANDS ================================== */

void Mimic_CMD_SPI_INIT(Mimic_Command_t *cmd)
{
    if (cmd->argc < 3)
    {
        Mimic_SendResponse("Usage: SPI_INIT <1-3> <MASTER|SLAVE> <SPEED_HZ> [CPOL] [CPHA] [8|16] [MSB|LSB] [CS_PIN]\r\n");
        return;
    }

    SPI_HandleTypeDef *hspi = Mimic_GetSPIHandle(cmd->args[0]);
    int spi_idx = Mimic_GetSPIIndex(hspi);
    if (hspi == NULL || spi_idx < 0)
    {
        Mimic_SendResponse("ERROR: Invalid SPI instance (use 1-3)\r\n");
        return;
    }

    uint8_t is_slave = 0;
    if (strcasecmp(cmd->args[1], "SLAVE") == 0)
        is_slave = 1;
    else if (strcasecmp(cmd->args[1], "MASTER") != 0)
    {
        Mimic_SendResponse("ERROR: Mode must be MASTER or SLAVE\r\n");
        return;
    }

    if (is_slave && hspi != &hspi1)
    {
        Mimic_SendResponse("ERROR: SLAVE mode is currently supported on SPI1 only\r\n");
        return;
    }

    uint32_t speed = (uint32_t)strtoul(cmd->args[2], NULL, 10);
    if (speed < 100 || speed > 50000000)
    {
        Mimic_SendResponse("ERROR: Invalid speed (100-50000000 Hz)\r\n");
        return;
    }

    uint32_t cpol = SPI_POLARITY_LOW;
    if (cmd->argc >= 4)
    {
        if (strcmp(cmd->args[3], "1") == 0) cpol = SPI_POLARITY_HIGH;
        else if (strcmp(cmd->args[3], "0") != 0)
        {
            Mimic_SendResponse("ERROR: CPOL must be 0 or 1\r\n");
            return;
        }
    }

    uint32_t cpha = SPI_PHASE_1EDGE;
    if (cmd->argc >= 5)
    {
        if (strcmp(cmd->args[4], "1") == 0) cpha = SPI_PHASE_2EDGE;
        else if (strcmp(cmd->args[4], "0") != 0)
        {
            Mimic_SendResponse("ERROR: CPHA must be 0 or 1\r\n");
            return;
        }
    }

    uint32_t datasize = SPI_DATASIZE_8BIT;
    if (cmd->argc >= 6)
    {
        if (strcmp(cmd->args[5], "16") == 0) datasize = SPI_DATASIZE_16BIT;
        else if (strcmp(cmd->args[5], "8") != 0)
        {
            Mimic_SendResponse("ERROR: Data size must be 8 or 16\r\n");
            return;
        }
    }

    uint32_t firstbit = SPI_FIRSTBIT_MSB;
    if (cmd->argc >= 7)
    {
        if (strcasecmp(cmd->args[6], "LSB") == 0) firstbit = SPI_FIRSTBIT_LSB;
        else if (strcasecmp(cmd->args[6], "MSB") != 0)
        {
            Mimic_SendResponse("ERROR: Bit order must be MSB or LSB\r\n");
            return;
        }
    }

    /* Optional automatic CS pin for master mode */
    if (!is_slave && cmd->argc >= 8)
    {
        GPIO_TypeDef *cs_port;
        uint16_t cs_pin;
        if (!Mimic_ParsePin(cmd->args[7], &cs_port, &cs_pin))
        {
            Mimic_SendResponseF("ERROR: Invalid CS pin '%s'\r\n", cmd->args[7]);
            return;
        }
        Mimic_EnableGPIOClock(cs_port);
        GPIO_InitTypeDef cs_init = {0};
        cs_init.Pin = cs_pin;
        cs_init.Mode = GPIO_MODE_OUTPUT_PP;
        cs_init.Pull = GPIO_NOPULL;
        cs_init.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
        HAL_GPIO_Init(cs_port, &cs_init);
        HAL_GPIO_WritePin(cs_port, cs_pin, GPIO_PIN_SET);

        spi_cs_pins[spi_idx].port = cs_port;
        spi_cs_pins[spi_idx].pin = cs_pin;
        spi_cs_pins[spi_idx].configured = 1U;
    }
    else
    {
        spi_cs_pins[spi_idx].configured = 0U;
    }

    if (hspi == &hspi1)
    {
        spi1_slave_active = 0;
        EXTI->IMR &= ~EXTI_IMR_MR4;
        HAL_NVIC_DisableIRQ(EXTI4_IRQn);
        __HAL_RCC_SPI1_CLK_ENABLE();
        hspi->Instance = SPI1;
    }
    else if (hspi == &hspi2)
    {
        __HAL_RCC_SPI2_CLK_ENABLE();
        hspi->Instance = SPI2;
    }
    else
    {
        __HAL_RCC_SPI3_CLK_ENABLE();
        hspi->Instance = SPI3;
    }

    HAL_SPI_DeInit(hspi);
    Mimic_ConfigureSPIGPIO(hspi->Instance, is_slave);

    hspi->Init.Mode = is_slave ? SPI_MODE_SLAVE : SPI_MODE_MASTER;
    hspi->Init.Direction = SPI_DIRECTION_2LINES;
    hspi->Init.DataSize = datasize;
    hspi->Init.CLKPolarity = cpol;
    hspi->Init.CLKPhase = cpha;
    hspi->Init.NSS = is_slave ? SPI_NSS_HARD_INPUT : SPI_NSS_SOFT;
    hspi->Init.FirstBit = firstbit;
    hspi->Init.TIMode = SPI_TIMODE_DISABLE;
    hspi->Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;

    if (!is_slave)
    {
        uint32_t pclk = (hspi->Instance == SPI1) ? HAL_RCC_GetPCLK2Freq() : HAL_RCC_GetPCLK1Freq();
        hspi->Init.BaudRatePrescaler = Mimic_SelectSPIPrescaler(pclk, speed);
    }

    if (HAL_SPI_Init(hspi) != HAL_OK)
    {
        hspi->Instance = NULL;
        Mimic_SendResponse("ERROR: SPI init failed\r\n");
        return;
    }

    if (is_slave)
    {
        if (datasize != SPI_DATASIZE_8BIT)
        {
            Mimic_SendResponse("ERROR: SPI1 slave register-map mode requires 8-bit data size\r\n");
            HAL_SPI_DeInit(hspi);
            hspi->Instance = NULL;
            return;
        }
        memset(spi_register_map[0], 0, MIMIC_REG_MAP_SIZE);
        spi1_reg_addr = 0;
        spi1_expect_data = 0;
        spi1_tx_buf = 0x00;
        spi1_slave_active = 1U;

        HAL_NVIC_SetPriority(SPI1_IRQn, 3, 0);
        HAL_NVIC_EnableIRQ(SPI1_IRQn);
        Mimic_SPI1_EnableCSInterrupt();

        HAL_SPI_TransmitReceive_IT(hspi, &spi1_tx_buf, &spi1_rx_buf, 1);
        Mimic_SendResponseF("OK: SPI1 initialized as SLAVE (CPOL=%lu CPHA=%lu)\r\n",
                            (cpol == SPI_POLARITY_HIGH) ? 1UL : 0UL,
                            (cpha == SPI_PHASE_2EDGE) ? 1UL : 0UL);
    }
    else
    {
        Mimic_SendResponseF("OK: SPI%d initialized as MASTER\r\n", spi_idx + 1);
    }
}

void Mimic_CMD_SPI_SEND(Mimic_Command_t *cmd)
{
    if (cmd->argc < 2)
    {
        Mimic_SendResponse("Usage: SPI_SEND <1-3> <HEX_DATA>\r\n");
        return;
    }

    SPI_HandleTypeDef *hspi = Mimic_GetSPIHandle(cmd->args[0]);
    int spi_idx = Mimic_GetSPIIndex(hspi);
    if (hspi == NULL || spi_idx < 0 || hspi->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: SPI not initialized\r\n");
        return;
    }

    char hex_str[MIMIC_MAX_CMD_LEN] = {0};
    size_t pos = 0;
    for (int i = 1; i < cmd->argc && pos < sizeof(hex_str) - 1; i++)
    {
        if (i > 1 && pos < sizeof(hex_str) - 1) hex_str[pos++] = ' ';
        size_t n = strlen(cmd->args[i]);
        if (n > sizeof(hex_str) - 1 - pos) n = sizeof(hex_str) - 1 - pos;
        memcpy(&hex_str[pos], cmd->args[i], n);
        pos += n;
    }

    uint8_t data[64];
    uint16_t len = Mimic_ParseHexData(hex_str, data, sizeof(data));
    if (len == 0)
    {
        Mimic_SendResponse("ERROR: Invalid hex data\r\n");
        return;
    }

    uint16_t xfer_count = len;
    if (hspi->Init.DataSize == SPI_DATASIZE_16BIT)
    {
        if (len % 2 != 0)
        {
            Mimic_SendResponse("ERROR: 16-bit mode requires an even number of bytes\r\n");
            return;
        }
        xfer_count = (uint16_t)(len / 2);
    }

    Mimic_SPI_SetCS((uint8_t)spi_idx, GPIO_PIN_RESET);
    HAL_StatusTypeDef status = HAL_SPI_Transmit(hspi, data, xfer_count, 1000);
    Mimic_SPI_SetCS((uint8_t)spi_idx, GPIO_PIN_SET);

    if (status == HAL_OK)
        Mimic_SendResponseF("OK: Sent %u bytes\r\n", len);
    else
        Mimic_SendResponse("ERROR: Transmit failed\r\n");
}

void Mimic_CMD_SPI_RECV(Mimic_Command_t *cmd)
{
    if (cmd->argc < 2)
    {
        Mimic_SendResponse("Usage: SPI_RECV <1-3> <LENGTH> [TIMEOUT_MS]\r\n");
        return;
    }

    SPI_HandleTypeDef *hspi = Mimic_GetSPIHandle(cmd->args[0]);
    int spi_idx = Mimic_GetSPIIndex(hspi);
    if (hspi == NULL || spi_idx < 0 || hspi->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: SPI not initialized\r\n");
        return;
    }

    uint16_t length = (uint16_t)atoi(cmd->args[1]);
    if (length == 0 || length > 64)
    {
        Mimic_SendResponse("ERROR: Length must be 1-64\r\n");
        return;
    }

    uint16_t xfer_count = length;
    if (hspi->Init.DataSize == SPI_DATASIZE_16BIT)
    {
        if (length % 2 != 0)
        {
            Mimic_SendResponse("ERROR: 16-bit mode requires an even byte length\r\n");
            return;
        }
        xfer_count = (uint16_t)(length / 2);
    }

    uint32_t timeout = (cmd->argc >= 3) ? (uint32_t)strtoul(cmd->args[2], NULL, 10) : 1000U;
    uint8_t buffer[64] = {0};

    Mimic_SPI_SetCS((uint8_t)spi_idx, GPIO_PIN_RESET);
    HAL_StatusTypeDef status = HAL_SPI_Receive(hspi, buffer, xfer_count, timeout);
    Mimic_SPI_SetCS((uint8_t)spi_idx, GPIO_PIN_SET);

    if (status == HAL_OK)
    {
        Mimic_SendResponseF("OK: Received %u bytes: ", length);
        for (uint16_t i = 0; i < length; i++)
            Mimic_SendResponseF("%02X ", buffer[i]);
        Mimic_SendResponse("\r\n");
    }
    else if (status == HAL_TIMEOUT)
    {
        Mimic_SendResponse("TIMEOUT: No data received\r\n");
    }
    else
    {
        Mimic_SendResponse("ERROR: Receive failed\r\n");
    }
}

void Mimic_CMD_SPI_TRANSFER(Mimic_Command_t *cmd)
{
    if (cmd->argc < 2)
    {
        Mimic_SendResponse("Usage: SPI_TRANSFER <1-3> <HEX_DATA>\r\n");
        return;
    }

    SPI_HandleTypeDef *hspi = Mimic_GetSPIHandle(cmd->args[0]);
    int spi_idx = Mimic_GetSPIIndex(hspi);
    if (hspi == NULL || spi_idx < 0 || hspi->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: SPI not initialized\r\n");
        return;
    }

    char hex_str[MIMIC_MAX_CMD_LEN] = {0};
    size_t pos = 0;
    for (int i = 1; i < cmd->argc && pos < sizeof(hex_str) - 1; i++)
    {
        if (i > 1 && pos < sizeof(hex_str) - 1) hex_str[pos++] = ' ';
        size_t n = strlen(cmd->args[i]);
        if (n > sizeof(hex_str) - 1 - pos) n = sizeof(hex_str) - 1 - pos;
        memcpy(&hex_str[pos], cmd->args[i], n);
        pos += n;
    }

    uint8_t tx_data[64];
    uint8_t rx_data[64] = {0};
    uint16_t len = Mimic_ParseHexData(hex_str, tx_data, sizeof(tx_data));
    if (len == 0)
    {
        Mimic_SendResponse("ERROR: Invalid hex data\r\n");
        return;
    }

    uint16_t xfer_count = len;
    if (hspi->Init.DataSize == SPI_DATASIZE_16BIT)
    {
        if (len % 2 != 0)
        {
            Mimic_SendResponse("ERROR: 16-bit mode requires an even number of bytes\r\n");
            return;
        }
        xfer_count = (uint16_t)(len / 2);
    }

    Mimic_SPI_SetCS((uint8_t)spi_idx, GPIO_PIN_RESET);
    HAL_StatusTypeDef status = HAL_SPI_TransmitReceive(hspi, tx_data, rx_data, xfer_count, 1000);
    Mimic_SPI_SetCS((uint8_t)spi_idx, GPIO_PIN_SET);

    if (status == HAL_OK)
    {
        Mimic_SendResponseF("OK: Transfer %u bytes RX: ", len);
        for (uint16_t i = 0; i < len; i++)
            Mimic_SendResponseF("%02X ", rx_data[i]);
        Mimic_SendResponse("\r\n");
    }
    else
    {
        Mimic_SendResponse("ERROR: Transfer failed\r\n");
    }
}

void Mimic_CMD_SPI_CS(Mimic_Command_t *cmd)
{
    if (cmd->argc < 2)
    {
        Mimic_SendResponse("Usage: SPI_CS <PIN> <HIGH|LOW>\r\n");
        return;
    }

    GPIO_TypeDef *port;
    uint16_t pin;
    if (!Mimic_ParsePin(cmd->args[0], &port, &pin))
    {
        Mimic_SendResponseF("ERROR: Invalid pin '%s'\r\n", cmd->args[0]);
        return;
    }

    GPIO_PinState level;
    if (strcasecmp(cmd->args[1], "HIGH") == 0)
        level = GPIO_PIN_SET;
    else if (strcasecmp(cmd->args[1], "LOW") == 0)
        level = GPIO_PIN_RESET;
    else
    {
        Mimic_SendResponse("ERROR: State must be HIGH or LOW\r\n");
        return;
    }

    Mimic_EnableGPIOClock(port);
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    GPIO_InitStruct.Pin = pin;
    GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(port, &GPIO_InitStruct);
    HAL_GPIO_WritePin(port, pin, level);

    Mimic_SendResponseF("OK: CS %s = %s\r\n", cmd->args[0], level == GPIO_PIN_SET ? "HIGH" : "LOW");
}

void Mimic_CMD_SPI_STATUS(Mimic_Command_t *cmd)
{
    Mimic_SendResponse("SPI Status:\r\n");
    static const char *const names[MIMIC_SPI_COUNT] = {"SPI1", "SPI2", "SPI3"};
    SPI_HandleTypeDef *handles[MIMIC_SPI_COUNT] = {&hspi1, &hspi2, &hspi3};
    static const char *const pins[MIMIC_SPI_COUNT] = {
        "PA5/PA6/PA7 (NSS:PA4)",
        "PB13/PB14/PB15",
        "PB3/PB4/PB5"
    };

    for (int i = 0; i < MIMIC_SPI_COUNT; i++)
    {
        if (handles[i]->Instance != NULL)
        {
            if (handles[i]->Init.Mode == SPI_MODE_SLAVE)
            {
                Mimic_SendResponseF("  %s: SLAVE, external clk, %s (%s)\r\n",
                                    names[i],
                                    (handles[i]->Init.DataSize == SPI_DATASIZE_16BIT) ? "16-bit" : "8-bit",
                                    pins[i]);
            }
            else
            {
                uint32_t pclk = (i == 0) ? HAL_RCC_GetPCLK2Freq() : HAL_RCC_GetPCLK1Freq();
                uint32_t div = 2U << ((handles[i]->Init.BaudRatePrescaler >> 3) & 0x07U);
                uint32_t speed = pclk / div;

                Mimic_SendResponseF("  %s: MASTER, %lu Hz, %s (%s)\r\n",
                                    names[i],
                                    speed,
                                    (handles[i]->Init.DataSize == SPI_DATASIZE_16BIT) ? "16-bit" : "8-bit",
                                    pins[i]);
            }
        }
        else
        {
            Mimic_SendResponseF("  %s: Not initialized (%s)\r\n", names[i], pins[i]);
        }
    }
}

/* ========================== SPI1 SLAVE CALLBACKS ========================== */

/**
  * @brief  Generic 7-bit register-addressed SPI1 slave callback.
  *         First byte: bit 7 = read(1)/write(0), bits 6..0 = register address.
  *         Subsequent bytes: read or write spi_register_map[0] with auto-increment.
  */
void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi->Instance != SPI1 || !spi1_slave_active) return;

    uint8_t rx_byte = spi1_rx_buf;

    if (!spi1_expect_data)
    {
        spi1_is_write = (uint8_t)((rx_byte & 0x80U) == 0U);
        spi1_reg_addr = (uint8_t)(rx_byte & 0x7FU);
        spi1_expect_data = 1U;
        spi1_tx_buf = spi_register_map[0][spi1_reg_addr];
    }
    else
    {
        if (spi1_is_write)
        {
            spi_register_map[0][spi1_reg_addr] = rx_byte;
        }
        spi1_reg_addr = (uint8_t)((spi1_reg_addr + 1U) & 0x7FU);
        spi1_tx_buf = spi_register_map[0][spi1_reg_addr];
    }

    HAL_SPI_TransmitReceive_IT(hspi, &spi1_tx_buf, &spi1_rx_buf, 1);
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == GPIO_PIN_4 && spi1_slave_active)
    {
        if ((GPIOA->IDR & GPIO_PIN_4) == 0U)
        {
            spi1_expect_data = 0;
            spi1_is_write = 0;
            spi1_tx_buf = 0x00;
            HAL_SPI_Abort_IT(&hspi1);
            HAL_SPI_TransmitReceive_IT(&hspi1, &spi1_tx_buf, &spi1_rx_buf, 1);
        }
    }
}

void Mimic_SPI_Sync(void)
{
    if (!spi1_slave_active) return;
    if ((GPIOA->IDR & GPIO_PIN_4) != 0U)
    {
        spi1_expect_data = 0;
        spi1_tx_buf = 0x00;
    }
}

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi->Instance == SPI1 && spi1_slave_active)
    {
        HAL_SPI_Abort_IT(hspi);
        spi1_expect_data = 0;
        spi1_tx_buf = 0x00;
        HAL_SPI_TransmitReceive_IT(hspi, &spi1_tx_buf, &spi1_rx_buf, 1);
    }
}
