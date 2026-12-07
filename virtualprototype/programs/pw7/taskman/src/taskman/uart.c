#include <assert.h>
#include <defs.h>
#include <platform.h>
#include <taskman/taskman.h>
#include <taskman/uart.h>
#include <uart.h>

#include <implement_me.h>

#define UART_BUFFER_CAPACITY 64

#pragma region "UART Buffer"

/**
 * @brief A basic circular queue structure used as UART internal buffer.
 *
 */
struct uart_buffer {
    /** @brief UART buffer data. */
    uint8_t data[UART_BUFFER_CAPACITY];

    /** @brief Head of the buffer. */
    size_t head;

    /** @brief Size of the buffer. */
    size_t size;
};

static void uart_buffer_init(struct uart_buffer* uart_buffer) {
    uart_buffer->head = 0;
    uart_buffer->size = 0;
}

static int uart_buffer_nonempty(struct uart_buffer* uart_buffer) {
    return uart_buffer->size > 0;
}

static int uart_buffer_empty(struct uart_buffer* uart_buffer) {
    return uart_buffer->size == 0;
}

static int uart_buffer_nonfull(struct uart_buffer* uart_buffer) {
    return uart_buffer->size < UART_BUFFER_CAPACITY;
}

static int uart_buffer_full(struct uart_buffer* uart_buffer) {
    return uart_buffer->size == UART_BUFFER_CAPACITY;
}

static uint8_t uart_buffer_head(struct uart_buffer* uart_buffer) {
    return uart_buffer->data[uart_buffer->head];
}

static void uart_buffer_put(struct uart_buffer* uart_buffer, uint8_t ch) {
    die_if_not(uart_buffer_nonfull(uart_buffer));
    uart_buffer->data[(uart_buffer->head + uart_buffer->size) % UART_BUFFER_CAPACITY] = ch;
    uart_buffer->size++;
}

static uint8_t uart_buffer_pop(struct uart_buffer* uart_buffer) {
    die_if_not(uart_buffer_nonempty(uart_buffer));
    uint8_t result = uart_buffer->data[uart_buffer->head];
    uart_buffer->head = (uart_buffer->head + 1) % UART_BUFFER_CAPACITY;
    uart_buffer->size--;
    return result;
}

#pragma endregion

struct wait_data {
    uint8_t* buffer;
    size_t buffer_capacity;
    size_t length;
};

__global static struct {
    struct taskman_handler handler;

    /** @brief the coroutine that waits for UART input */
    void* stack;

    /** @brief UART internal buffer */
    struct uart_buffer uart_buffer;
} uart_handler;

static int on_wait(struct taskman_handler* handler, void* stack, void* arg) {
    UNUSED(handler);

    die_if_not_f(uart_handler.stack == NULL, "only one task can wait for UART input at a time!");
    uart_handler.stack = stack;

    struct wait_data* wait_data = (struct wait_data*)arg;
    return 0;
}

static int can_resume(struct taskman_handler* handler, void* stack, void* arg) {
    UNUSED(handler);
    UNUSED(stack);

    struct wait_data* wait_data = (struct wait_data*)arg;
    struct uart_buffer* uart_buffer = &uart_handler.uart_buffer;

    if (wait_data->buffer_capacity == 0) {
        uart_handler.stack = NULL;
        return 1;
    }

    while (uart_buffer_nonempty(uart_buffer) &&
           wait_data->length < wait_data->buffer_capacity - 1) {
        uint8_t ch = uart_buffer_pop(uart_buffer);

        if (ch == '\n' || ch == '\r') {
            if (ch == '\r' && uart_buffer_nonempty(uart_buffer) &&
                uart_buffer_head(uart_buffer) == '\n') {
                uart_buffer_pop(uart_buffer);
            }
            wait_data->buffer[wait_data->length] = '\0';
            uart_handler.stack = NULL;
            return 1;
        }

        wait_data->buffer[wait_data->length++] = ch;
    }

    if (wait_data->length >= wait_data->buffer_capacity - 1) {
        wait_data->buffer[wait_data->length] = '\0';
        uart_handler.stack = NULL;
        return 1;
    }

    return 0;
}

static void loop(struct taskman_handler* handler) {
    UNUSED(handler);

    volatile char* uart = (volatile char*)UART_BASE;
    struct uart_buffer* uart_buffer = &uart_handler.uart_buffer;

    while ((uart[UART_LINE_STATUS_REGISTER] & UART_RX_AVAILABLE_MASK) != 0) {
        uint8_t ch = (uint8_t)(*uart);
        if (uart_buffer_nonfull(uart_buffer)) {
            uart_buffer_put(uart_buffer, ch);
        }
    }
}

void taskman_uart_glinit() {
    uart_handler.handler.name = "uart";
    uart_handler.handler.on_wait = &on_wait;
    uart_handler.handler.can_resume = &can_resume;
    uart_handler.handler.loop = &loop;

    uart_handler.stack = NULL;
    uart_buffer_init(&uart_handler.uart_buffer);

    taskman_register(&uart_handler.handler);
}

size_t __no_optimize taskman_uart_getline(uint8_t* buffer, size_t capacity) {
    struct wait_data wait_data = {
        .buffer = buffer,
        .buffer_capacity = capacity,
        .length = 0
    };
    taskman_wait(&uart_handler.handler, (void*)&wait_data);
    return wait_data.length;
}
