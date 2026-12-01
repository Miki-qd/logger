#include "app_main.h"
#include "main.h"
#include <cstdio>
#include <cstring>

extern UART_HandleTypeDef huart1;

class LedBlinker {
private:
    GPIO_TypeDef* port_;
    uint16_t pin_;
    UART_HandleTypeDef* uart_;
    uint32_t counter_;

public:
    LedBlinker(GPIO_TypeDef* port, uint16_t pin, UART_HandleTypeDef* uart)
        : port_(port), pin_(pin), uart_(uart), counter_(0) {}

    void pulse(uint32_t on_ms, uint32_t off_ms) {
        counter_++;

        char msg[64];
        int len = std::snprintf(msg, sizeof(msg), "[ERROR #%lu] Sygnal z STM32\r\n", static_cast<unsigned long>(counter_));
        if (len > 0 && uart_ != nullptr) {
            HAL_UART_Transmit(uart_, reinterpret_cast<uint8_t*>(msg), static_cast<uint16_t>(len), 100);
        }

        HAL_GPIO_WritePin(port_, pin_, GPIO_PIN_SET);
        HAL_Delay(on_ms);
        HAL_GPIO_WritePin(port_, pin_, GPIO_PIN_RESET);
        HAL_Delay(off_ms);
    }

    void update(uint32_t on_ms, uint32_t off_ms) {
        static uint32_t stateStart = 0;
        static bool ledOn = false;
        uint32_t now = HAL_GetTick();

        if (stateStart == 0) {
            stateStart = now;
        }

        if (!ledOn && now - stateStart >= off_ms) {
            counter_++;

            char msg[64];
            int len = std::snprintf(msg, sizeof(msg), "[ERROR #%lu] Sygnal z STM32\r\n", static_cast<unsigned long>(counter_));
            if (len > 0 && uart_ != nullptr) {
                HAL_UART_Transmit(uart_, reinterpret_cast<uint8_t*>(msg), static_cast<uint16_t>(len), 100);
            }

            HAL_GPIO_WritePin(port_, pin_, GPIO_PIN_SET);
            ledOn = true;
            stateStart = now;
        } else if (ledOn && now - stateStart >= on_ms) {
            HAL_GPIO_WritePin(port_, pin_, GPIO_PIN_RESET);
            ledOn = false;
            stateStart = now;
        }
    }
};

static LedBlinker userLed(GPIOA, GPIO_PIN_5, &huart1);
static char uartLine[129];
static uint16_t uartLineLength = 0;
static bool uartLineOverflow = false;

static void uart_process_char(char c) {
    if (c == '\r') {
        return;
    }

    if (c == '\n') {
        if (!uartLineOverflow && uartLineLength > 0) {
            uartLine[uartLineLength] = '\0';
            if (std::strcmp(uartLine, "PING") == 0) {
                static const char pong[] = "PONG\n";
                HAL_UART_Transmit(&huart1, reinterpret_cast<const uint8_t*>(pong),
                                  static_cast<uint16_t>(sizeof(pong) - 1), 100);
            }
        }

        uartLineLength = 0;
        uartLineOverflow = false;
        return;
    }

    if (uartLineLength < sizeof(uartLine) - 1) {
        uartLine[uartLineLength++] = c;
    } else {
        uartLineOverflow = true;
    }
}

void app_main_setup(void) {
}

void app_main_loop(void) {
    uint8_t c = 0;
    if (HAL_UART_Receive(&huart1, &c, 1, 20) == HAL_OK) {
        uart_process_char(static_cast<char>(c));
    }

    userLed.update(100, 3000);
}