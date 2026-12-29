#include "mimic.h"

I2C_HandleTypeDef hi2c1;
I2C_HandleTypeDef hi2c2;
I2C_HandleTypeDef hi2c3;

static Mimic_I2C_State_t i2c_states[MIMIC_I2C_COUNT] = {0};

/* Per-instance 256-byte shadow register maps (generic, sensor-agnostic) */
uint8_t i2c_register_map[MIMIC_I2C_COUNT][MIMIC_REG_MAP_SIZE] = {0};
static uint8_t i2c_reg_addr[MIMIC_I2C_COUNT] = {0};
static uint8_t i2c_first_byte_received[MIMIC_I2C_COUNT] = {0};
static uint8_t i2c_slave_rx_byte[MIMIC_I2C_COUNT] = {0};

/* ========================== I2C HELPERS =================================== */

static int Mimic_GetI2CIndex(const I2C_HandleTypeDef *hi2c)
{
    if (hi2c == &hi2c1) return 0;
    if (hi2c == &hi2c2) return 1;
    if (hi2c == &hi2c3) return 2;
    return -1;
}

static I2C_HandleTypeDef* Mimic_GetI2CHandle(const char *instance)
{
    if (strcmp(instance, "1") == 0 || strcasecmp(instance, "I2C1") == 0) return &hi2c1;
    if (strcmp(instance, "2") == 0 || strcasecmp(instance, "I2C2") == 0) return &hi2c2;
    if (strcmp(instance, "3") == 0 || strcasecmp(instance, "I2C3") == 0) return &hi2c3;
    return NULL;
}

static void Mimic_ConfigureI2CGPIO(I2C_TypeDef *instance)
{
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    GPIO_InitStruct.Mode = GPIO_MODE_AF_OD;
    GPIO_InitStruct.Pull = GPIO_PULLUP;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;

    if (instance == I2C1)
    {
        /* I2C1: PB6 (SCL, AF4), PB7 (SDA, AF4) */
        __HAL_RCC_GPIOB_CLK_ENABLE();
        GPIO_InitStruct.Pin = GPIO_PIN_6 | GPIO_PIN_7;
        GPIO_InitStruct.Alternate = GPIO_AF4_I2C1;
        HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);
    }
    else if (instance == I2C2)
    {
        /* I2C2 on STM32F411CEU6 BlackPill: PB10 (SCL, AF4), PB3 (SDA, AF9) */
        __HAL_RCC_GPIOB_CLK_ENABLE();
        GPIO_InitStruct.Pin = GPIO_PIN_10;
        GPIO_InitStruct.Alternate = GPIO_AF4_I2C2;
        HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

        GPIO_InitStruct.Pin = GPIO_PIN_3;
        GPIO_InitStruct.Alternate = GPIO_AF9_I2C2;
        HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);
    }
    else if (instance == I2C3)
    {
        /* I2C3 on STM32F411CEU6 BlackPill: PA8 (SCL, AF4), PB4 (SDA, AF9) */
        __HAL_RCC_GPIOA_CLK_ENABLE();
        __HAL_RCC_GPIOB_CLK_ENABLE();
        GPIO_InitStruct.Pin = GPIO_PIN_8;
        GPIO_InitStruct.Alternate = GPIO_AF4_I2C3;
        HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

        GPIO_InitStruct.Pin = GPIO_PIN_4;
        GPIO_InitStruct.Alternate = GPIO_AF9_I2C3;
        HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);
    }
}

static void Mimic_EnableI2CInterrupts(int idx)
{
    if (idx == 0)
    {
        HAL_NVIC_SetPriority(I2C1_EV_IRQn, 2, 0);
        HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
        HAL_NVIC_SetPriority(I2C1_ER_IRQn, 2, 0);
        HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);
    }
    else if (idx == 1)
    {
        HAL_NVIC_SetPriority(I2C2_EV_IRQn, 2, 0);
        HAL_NVIC_EnableIRQ(I2C2_EV_IRQn);
        HAL_NVIC_SetPriority(I2C2_ER_IRQn, 2, 0);
        HAL_NVIC_EnableIRQ(I2C2_ER_IRQn);
    }
    else if (idx == 2)
    {
        HAL_NVIC_SetPriority(I2C3_EV_IRQn, 2, 0);
        HAL_NVIC_EnableIRQ(I2C3_EV_IRQn);
        HAL_NVIC_SetPriority(I2C3_ER_IRQn, 2, 0);
        HAL_NVIC_EnableIRQ(I2C3_ER_IRQn);
    }
}

/* ========================== I2C COMMANDS ================================== */

void Mimic_CMD_I2C_INIT(Mimic_Command_t *cmd)
{
    if (cmd->argc < 3)
    {
        Mimic_SendResponse("Usage: I2C_INIT <1-3> <MASTER|SLAVE> <SPEED_HZ|HEX_ADDR>\r\n");
        return;
    }

    I2C_HandleTypeDef *hi2c = Mimic_GetI2CHandle(cmd->args[0]);
    int idx = Mimic_GetI2CIndex(hi2c);
    if (hi2c == NULL || idx < 0)
    {
        Mimic_SendResponse("ERROR: Invalid I2C instance (use 1-3)\r\n");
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

    uint32_t val = 0;
    if (is_slave)
    {
        val = (uint32_t)strtoul(cmd->args[2], NULL, 16);
        if (val < 1 || val > 0x7F)
        {
            Mimic_SendResponse("ERROR: Slave 7-bit address must be 0x01-0x7F\r\n");
            return;
        }
    }
    else
    {
        val = (uint32_t)strtoul(cmd->args[2], NULL, 10);
        if (val < 1000 || val > 400000)
        {
            Mimic_SendResponse("ERROR: Speed must be 1000-400000 Hz\r\n");
            return;
        }
    }

    if (hi2c == &hi2c1)
    {
        __HAL_RCC_I2C1_CLK_ENABLE();
        hi2c->Instance = I2C1;
    }
    else if (hi2c == &hi2c2)
    {
        __HAL_RCC_I2C2_CLK_ENABLE();
        hi2c->Instance = I2C2;
    }
    else
    {
        __HAL_RCC_I2C3_CLK_ENABLE();
        hi2c->Instance = I2C3;
    }

    Mimic_ConfigureI2CGPIO(hi2c->Instance);
    HAL_I2C_DeInit(hi2c);

    hi2c->Init.ClockSpeed = is_slave ? 100000U : val;
    hi2c->Init.DutyCycle = I2C_DUTYCYCLE_2;
    hi2c->Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
    hi2c->Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    hi2c->Init.OwnAddress1 = is_slave ? (val << 1) : 0U;
    hi2c->Init.OwnAddress2 = 0U;
    hi2c->Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    hi2c->Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;

    if (HAL_I2C_Init(hi2c) != HAL_OK)
    {
        hi2c->Instance = NULL;
        Mimic_SendResponse("ERROR: I2C init failed\r\n");
        return;
    }

    i2c_states[idx].is_slave = is_slave;

    if (is_slave)
    {
        memset(i2c_register_map[idx], 0, MIMIC_REG_MAP_SIZE);
        i2c_reg_addr[idx] = 0;
        i2c_first_byte_received[idx] = 0;

        Mimic_EnableI2CInterrupts(idx);
        if (HAL_I2C_EnableListen_IT(hi2c) != HAL_OK)
        {
            Mimic_SendResponse("ERROR: Failed to enable I2C slave listen mode\r\n");
            return;
        }
        Mimic_SendResponseF("OK: I2C%d initialized as SLAVE at 0x%02lX\r\n", idx + 1, val);
    }
    else
    {
        Mimic_SendResponseF("OK: I2C%d initialized as MASTER at %lu Hz\r\n", idx + 1, val);
    }
}

void Mimic_CMD_I2C_SCAN(Mimic_Command_t *cmd)
{
    if (cmd->argc < 1)
    {
        Mimic_SendResponse("Usage: I2C_SCAN <1-3>\r\n");
        return;
    }

    I2C_HandleTypeDef *hi2c = Mimic_GetI2CHandle(cmd->args[0]);
    int idx = Mimic_GetI2CIndex(hi2c);
    if (hi2c == NULL || idx < 0 || hi2c->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: I2C not initialized\r\n");
        return;
    }
    if (i2c_states[idx].is_slave)
    {
        Mimic_SendResponse("ERROR: I2C_SCAN requires MASTER mode\r\n");
        return;
    }

    Mimic_SendResponseF("Scanning I2C%d bus...\r\n", idx + 1);
    uint8_t found = 0;
    for (uint16_t addr = 1; addr < 128; addr++)
    {
        if (HAL_I2C_IsDeviceReady(hi2c, (uint16_t)(addr << 1), 2, 10) == HAL_OK)
        {
            Mimic_SendResponseF("Found device at 0x%02X\r\n", addr);
            found++;
        }
    }
    Mimic_SendResponseF("OK: Scan complete (%u device(s) found)\r\n", found);
}

void Mimic_CMD_I2C_WRITE(Mimic_Command_t *cmd)
{
    if (cmd->argc < 3)
    {
        Mimic_SendResponse("Usage: I2C_WRITE <1-3> <HEX_ADDR> <HEX_DATA>\r\n");
        return;
    }

    I2C_HandleTypeDef *hi2c = Mimic_GetI2CHandle(cmd->args[0]);
    int idx = Mimic_GetI2CIndex(hi2c);
    if (hi2c == NULL || idx < 0 || hi2c->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: I2C not initialized\r\n");
        return;
    }
    if (i2c_states[idx].is_slave)
    {
        Mimic_SendResponse("ERROR: I2C is in SLAVE mode; use REG_SET / REG_DATA instead\r\n");
        return;
    }

    uint16_t addr = (uint16_t)strtoul(cmd->args[1], NULL, 16);
    if (addr < 1 || addr > 0x7F)
    {
        Mimic_SendResponse("ERROR: Address must be 0x01-0x7F\r\n");
        return;
    }

    char hex_str[MIMIC_MAX_CMD_LEN] = {0};
    size_t pos = 0;
    for (int i = 2; i < cmd->argc && pos < sizeof(hex_str) - 1; i++)
    {
        if (i > 2 && pos < sizeof(hex_str) - 1) hex_str[pos++] = ' ';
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

    HAL_StatusTypeDef status = HAL_I2C_Master_Transmit(hi2c, (uint16_t)(addr << 1), data, len, 1000);
    if (status == HAL_OK)
        Mimic_SendResponseF("OK: Write complete (%u bytes)\r\n", len);
    else
        Mimic_SendResponseF("ERROR: Write failed (status %d)\r\n", status);
}

void Mimic_CMD_I2C_READ(Mimic_Command_t *cmd)
{
    if (cmd->argc < 3)
    {
        Mimic_SendResponse("Usage: I2C_READ <1-3> <HEX_ADDR> <LENGTH>\r\n");
        return;
    }

    I2C_HandleTypeDef *hi2c = Mimic_GetI2CHandle(cmd->args[0]);
    int idx = Mimic_GetI2CIndex(hi2c);
    if (hi2c == NULL || idx < 0 || hi2c->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: I2C not initialized\r\n");
        return;
    }
    if (i2c_states[idx].is_slave)
    {
        Mimic_SendResponse("ERROR: I2C is in SLAVE mode; use REG_GET to inspect registers\r\n");
        return;
    }

    uint16_t addr = (uint16_t)strtoul(cmd->args[1], NULL, 16);
    uint16_t length = (uint16_t)atoi(cmd->args[2]);
    if (addr < 1 || addr > 0x7F || length == 0 || length > 64)
    {
        Mimic_SendResponse("ERROR: Address must be 0x01-0x7F and length 1-64\r\n");
        return;
    }

    uint8_t buffer[64] = {0};
    HAL_StatusTypeDef status = HAL_I2C_Master_Receive(hi2c, (uint16_t)(addr << 1), buffer, length, 1000);
    if (status == HAL_OK)
    {
        Mimic_SendResponseF("OK: Read %u bytes: ", length);
        for (uint16_t i = 0; i < length; i++)
            Mimic_SendResponseF("%02X ", buffer[i]);
        Mimic_SendResponse("\r\n");
    }
    else
    {
        Mimic_SendResponseF("ERROR: Read failed (status %d)\r\n", status);
    }
}

void Mimic_CMD_I2C_WRITE_READ(Mimic_Command_t *cmd)
{
    if (cmd->argc < 4)
    {
        Mimic_SendResponse("Usage: I2C_WRITE_READ <1-3> <HEX_ADDR> <WRITE_HEX> <READ_LEN>\r\n");
        return;
    }

    I2C_HandleTypeDef *hi2c = Mimic_GetI2CHandle(cmd->args[0]);
    int idx = Mimic_GetI2CIndex(hi2c);
    if (hi2c == NULL || idx < 0 || hi2c->Instance == NULL)
    {
        Mimic_SendResponse("ERROR: I2C not initialized\r\n");
        return;
    }
    if (i2c_states[idx].is_slave)
    {
        Mimic_SendResponse("ERROR: I2C_WRITE_READ requires MASTER mode\r\n");
        return;
    }

    uint16_t addr = (uint16_t)strtoul(cmd->args[1], NULL, 16);
    uint8_t write_data[64];
    uint16_t write_len = Mimic_ParseHexData(cmd->args[2], write_data, sizeof(write_data));
    uint16_t read_len = (uint16_t)atoi(cmd->args[3]);
    if (addr < 1 || addr > 0x7F || write_len == 0 || read_len == 0 || read_len > 64)
    {
        Mimic_SendResponse("ERROR: Invalid address, write hex, or read length (1-64)\r\n");
        return;
    }

    uint8_t buffer[64] = {0};
    HAL_StatusTypeDef status;
    if (write_len == 1)
    {
        status = HAL_I2C_Mem_Read(hi2c, (uint16_t)(addr << 1), write_data[0],
                                  I2C_MEMADD_SIZE_8BIT, buffer, read_len, 1000);
    }
    else if (write_len == 2)
    {
        uint16_t mem_addr = (uint16_t)((write_data[0] << 8) | write_data[1]);
        status = HAL_I2C_Mem_Read(hi2c, (uint16_t)(addr << 1), mem_addr,
                                  I2C_MEMADD_SIZE_16BIT, buffer, read_len, 1000);
    }
    else
    {
        status = HAL_I2C_Master_Transmit(hi2c, (uint16_t)(addr << 1), write_data, write_len, 1000);
        if (status == HAL_OK)
            status = HAL_I2C_Master_Receive(hi2c, (uint16_t)(addr << 1), buffer, read_len, 1000);
    }

    if (status == HAL_OK)
    {
        Mimic_SendResponseF("OK: Read %u bytes from 0x%02X: ", read_len, addr);
        for (uint16_t i = 0; i < read_len; i++)
            Mimic_SendResponseF("%02X ", buffer[i]);
        Mimic_SendResponse("\r\n");
    }
    else
    {
        Mimic_SendResponseF("ERROR: Write/Read failed (status %d)\r\n", status);
    }
}

void Mimic_CMD_I2C_STATUS(Mimic_Command_t *cmd)
{
    Mimic_SendResponse("I2C Status:\r\n");
    static const char *const names[MIMIC_I2C_COUNT] = {"I2C1", "I2C2", "I2C3"};
    I2C_HandleTypeDef *handles[MIMIC_I2C_COUNT] = {&hi2c1, &hi2c2, &hi2c3};
    static const char *const pins[MIMIC_I2C_COUNT] = {
        "PB6(SCL)/PB7(SDA)",
        "PB10(SCL)/PB3(SDA)",
        "PA8(SCL)/PB4(SDA)"
    };

    for (int i = 0; i < MIMIC_I2C_COUNT; i++)
    {
        if (handles[i]->Instance != NULL)
        {
            if (i2c_states[i].is_slave)
            {
                Mimic_SendResponseF("  %s: SLAVE 0x%02lX (%s)\r\n",
                                    names[i], handles[i]->Init.OwnAddress1 >> 1, pins[i]);
            }
            else
            {
                Mimic_SendResponseF("  %s: MASTER %lu Hz (%s)\r\n",
                                    names[i], handles[i]->Init.ClockSpeed, pins[i]);
            }
        }
        else
        {
            Mimic_SendResponseF("  %s: Not initialized (%s)\r\n", names[i], pins[i]);
        }
    }
}

/* ==================== GENERIC SHADOW REGISTER MAPS ======================== */

static uint8_t* Mimic_ResolveRegMap(const char *bus, const char *inst_str)
{
    int inst = atoi(inst_str) - 1;
    if (strcasecmp(bus, "I2C") == 0)
    {
        if (inst < 0 || inst >= MIMIC_I2C_COUNT) return NULL;
        return i2c_register_map[inst];
    }
    if (strcasecmp(bus, "SPI") == 0)
    {
        if (inst < 0 || inst >= MIMIC_SPI_COUNT) return NULL;
        return spi_register_map[inst];
    }
    return NULL;
}

void Mimic_CMD_REG_SET(Mimic_Command_t *cmd)
{
    if (cmd->argc < 4)
    {
        Mimic_SendResponse("Usage: REG_SET <I2C|SPI> <INST> <REG> <VAL>\r\n");
        return;
    }

    uint8_t *map = Mimic_ResolveRegMap(cmd->args[0], cmd->args[1]);
    if (map == NULL)
    {
        Mimic_SendResponse("ERROR: Invalid bus or instance (I2C 1-3, SPI 1-3)\r\n");
        return;
    }

    uint8_t reg = (uint8_t)strtoul(cmd->args[2], NULL, 0);
    uint8_t val = (uint8_t)strtoul(cmd->args[3], NULL, 0);
    map[reg] = val;
    Mimic_SendResponseF("OK: %s[%s][0x%02X] = 0x%02X\r\n", cmd->args[0], cmd->args[1], reg, val);
}

void Mimic_CMD_REG_DATA(Mimic_Command_t *cmd)
{
    if (cmd->argc < 4)
    {
        Mimic_SendResponse("Usage: REG_DATA <I2C|SPI> <INST> <START_REG> <HEX>\r\n");
        return;
    }

    uint8_t *map = Mimic_ResolveRegMap(cmd->args[0], cmd->args[1]);
    if (map == NULL)
    {
        Mimic_SendResponse("ERROR: Invalid bus or instance (I2C 1-3, SPI 1-3)\r\n");
        return;
    }

    uint8_t start_reg = (uint8_t)strtoul(cmd->args[2], NULL, 0);
    uint16_t max_len = (uint16_t)(MIMIC_REG_MAP_SIZE - start_reg);
    uint8_t tmp[MIMIC_REG_MAP_SIZE];
    uint16_t len = Mimic_ParseHexData(cmd->args[3], tmp, max_len);
    if (len == 0)
    {
        Mimic_SendResponse("ERROR: Invalid hex data\r\n");
        return;
    }

    memcpy(&map[start_reg], tmp, len);
    Mimic_SendResponseF("OK: Loaded %u bytes into %s[%s] at 0x%02X\r\n",
                        len, cmd->args[0], cmd->args[1], start_reg);
}

void Mimic_CMD_REG_GET(Mimic_Command_t *cmd)
{
    if (cmd->argc < 3)
    {
        Mimic_SendResponse("Usage: REG_GET <I2C|SPI> <INST> <START_REG> [LEN]\r\n");
        return;
    }

    uint8_t *map = Mimic_ResolveRegMap(cmd->args[0], cmd->args[1]);
    if (map == NULL)
    {
        Mimic_SendResponse("ERROR: Invalid bus or instance (I2C 1-3, SPI 1-3)\r\n");
        return;
    }

    uint8_t start_reg = (uint8_t)strtoul(cmd->args[2], NULL, 0);
    uint16_t len = (cmd->argc >= 4) ? (uint16_t)atoi(cmd->args[3]) : 1U;
    if (len == 0 || len > 64 || (uint16_t)start_reg + len > MIMIC_REG_MAP_SIZE)
    {
        Mimic_SendResponse("ERROR: Invalid length (1-64 within 0x00-0xFF)\r\n");
        return;
    }

    Mimic_SendResponseF("OK: %s[%s][0x%02X]: ", cmd->args[0], cmd->args[1], start_reg);
    for (uint16_t i = 0; i < len; i++)
        Mimic_SendResponseF("%02X ", map[start_reg + i]);
    Mimic_SendResponse("\r\n");
}

/* ========================== I2C CALLBACKS ================================= */

void HAL_I2C_AddrCallback(I2C_HandleTypeDef *hi2c, uint8_t TransferDirection, uint16_t AddrMatchCode)
{
    (void)AddrMatchCode;
    int idx = Mimic_GetI2CIndex(hi2c);
    if (idx < 0) return;

    if (TransferDirection == I2C_DIRECTION_TRANSMIT)
    {
        i2c_first_byte_received[idx] = 0;
        HAL_I2C_Slave_Sequential_Receive_IT(hi2c, &i2c_slave_rx_byte[idx], 1, I2C_FIRST_FRAME);
    }
    else
    {
        uint16_t len = (uint16_t)(MIMIC_REG_MAP_SIZE - i2c_reg_addr[idx]);
        HAL_I2C_Slave_Sequential_Transmit_IT(hi2c, &i2c_register_map[idx][i2c_reg_addr[idx]],
                                             len, I2C_LAST_FRAME);
    }
}

void HAL_I2C_SlaveRxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    int idx = Mimic_GetI2CIndex(hi2c);
    if (idx < 0) return;

    if (i2c_first_byte_received[idx] == 0)
    {
        i2c_reg_addr[idx] = i2c_slave_rx_byte[idx];
        i2c_first_byte_received[idx] = 1;
    }
    else
    {
        /* Received byte was written directly into i2c_register_map[idx][i2c_reg_addr[idx]] */
        i2c_reg_addr[idx]++;
    }

    HAL_I2C_Slave_Sequential_Receive_IT(hi2c, &i2c_register_map[idx][i2c_reg_addr[idx]],
                                        1, I2C_NEXT_FRAME);
}

void HAL_I2C_SlaveTxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    (void)hi2c;
}

void HAL_I2C_ListenCpltCallback(I2C_HandleTypeDef *hi2c)
{
    HAL_I2C_EnableListen_IT(hi2c);
}

void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)
{
    HAL_I2C_EnableListen_IT(hi2c);
}
