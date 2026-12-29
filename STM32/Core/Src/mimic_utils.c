#include "mimic.h"

/* STM32F411CEU6 BlackPill exposes Ports A, B, C (PC13-15), and H (PH0-1) */
static const Mimic_PortMap_t port_map[] = {
    {'A', GPIOA},
    {'B', GPIOB},
    {'C', GPIOC},
    {'H', GPIOH},
    {0, NULL}
};

/* ========================== HELPER FUNCTIONS ============================== */

/**
  * @brief  Get GPIO port from character
  */
GPIO_TypeDef* Mimic_GetPort(char port_char)
{
    char upper = (char)toupper((unsigned char)port_char);

    for (int i = 0; port_map[i].port != NULL; i++)
    {
        if (port_map[i].name == upper)
        {
            return port_map[i].port;
        }
    }
    return NULL;
}

/**
  * @brief  Get GPIO pin mask from number (0-15)
  */
uint16_t Mimic_GetPin(uint8_t pin_num)
{
    if (pin_num > 15) return 0;
    return (uint16_t)(1U << pin_num);
}

/**
  * @brief  Enable peripheral clock for a GPIO port
  */
void Mimic_EnableGPIOClock(GPIO_TypeDef *port)
{
    if (port == GPIOA)      __HAL_RCC_GPIOA_CLK_ENABLE();
    else if (port == GPIOB) __HAL_RCC_GPIOB_CLK_ENABLE();
    else if (port == GPIOC) __HAL_RCC_GPIOC_CLK_ENABLE();
    else if (port == GPIOH) __HAL_RCC_GPIOH_CLK_ENABLE();
}

/**
  * @brief  Parse pin string like "A5", "PA5", or "C13"
  */
uint8_t Mimic_ParsePin(const char *pin_str, GPIO_TypeDef **port, uint16_t *pin)
{
    if (pin_str == NULL || strlen(pin_str) < 2) return 0;

    /* Support optional 'P' prefix (e.g., "PA4" or "A4") */
    const char *ptr = pin_str;
    if ((*ptr == 'P' || *ptr == 'p') && strlen(ptr) >= 3)
    {
        ptr++;
    }

    *port = Mimic_GetPort(*ptr);
    if (*port == NULL) return 0;

    const char *digits = ptr + 1;
    if (*digits == '\0') return 0;

    int pin_num = 0;
    for (const char *d = digits; *d != '\0'; d++)
    {
        if (!isdigit((unsigned char)*d)) return 0;
        pin_num = pin_num * 10 + (*d - '0');
        if (pin_num > 15) return 0;
    }

    *pin = Mimic_GetPin((uint8_t)pin_num);
    return (*pin != 0);
}

static int Mimic_HexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/**
  * @brief  Parse hex bytes (e.g., "A5 3C FF", "0xA5 0x3C", or "A53CFF")
  * @retval Number of bytes parsed, or 0 if invalid or empty
  */
uint16_t Mimic_ParseHexData(const char *hex_str, uint8_t *data, uint16_t max_len)
{
    uint16_t count = 0;
    const char *ptr = hex_str;

    while (*ptr && count < max_len)
    {
        while (*ptr == ' ' || *ptr == '\t' || *ptr == ',') ptr++;
        if (!*ptr) break;

        /* Allow optional 0x / 0X prefix */
        if (ptr[0] == '0' && (ptr[1] == 'x' || ptr[1] == 'X'))
        {
            ptr += 2;
        }

        int hi = Mimic_HexNibble(*ptr++);
        if (hi < 0) return 0;

        int lo = Mimic_HexNibble(*ptr);
        if (lo >= 0)
        {
            ptr++;
            data[count++] = (uint8_t)((hi << 4) | lo);
        }
        else if (*ptr == '\0' || *ptr == ' ' || *ptr == '\t' || *ptr == ',')
        {
            data[count++] = (uint8_t)hi;
        }
        else
        {
            return 0;
        }
    }

    return count;
}
