#include <assert.h>
#include <cache.h>
#include <defs.h>
#include <locks.h>
#include <taskman/taskman.h>

#include <implement_me.h>

/// @brief Maximum number of wait handlers.
#define TASKMAN_NUM_HANDLERS 32

/// @brief Maximum number of scheduled tasks.
#define TASKMAN_NUM_TASKS 128

/// @brief Maximum total stack size.
#define TASKMAN_STACK_SIZE (256 << 10)

#define TASKMAN_LOCK_ID 2

#define TASKMAN_LOCK()             \
    do {                           \
        get_lock(TASKMAN_LOCK_ID); \
    } while (0)

#define TASKMAN_RELEASE()              \
    do {                               \
        release_lock(TASKMAN_LOCK_ID); \
    } while (0)

__global static struct {
    /// @brief Wait handlers.
    struct taskman_handler* handlers[TASKMAN_NUM_HANDLERS];

    /// @brief Number of wait handlers;
    size_t handlers_count;

    /// @brief Stack area. Contains multiple independent stacks.
    uint8_t stack[TASKMAN_STACK_SIZE];

    /// @brief Stack offset (for the next allocation).
    size_t stack_offset;

    /// @brief Scheduled tasks.
    void* tasks[TASKMAN_NUM_TASKS];

    /// @brief Number of tasks scheduled.
    size_t tasks_count;

    /// @brief True if the task manager should stop.
    uint32_t should_stop;
} taskman;

/**
 * @brief Extra information attached to the coroutine used by the task manager.
 *
 */
struct task_data {
    struct {
        /// @brief Handler
        /// @note NULL if waiting on `coro_yield`.
        struct taskman_handler* handler;

        /// @brief Argument to the wait handler
        void* arg;
    } wait;

    /// @brief 1 if running, 0 otherwise.
    int running;
};

void taskman_glinit() {
    taskman.handlers_count = 0;
    taskman.stack_offset = 0;
    taskman.tasks_count = 0;
    taskman.should_stop = 0;
}

void* taskman_spawn(coro_fn_t coro_fn, void* arg, size_t stack_sz) {
    TASKMAN_LOCK();

    die_if_not(taskman.tasks_count < TASKMAN_NUM_TASKS);
    die_if_not(taskman.stack_offset + stack_sz <= TASKMAN_STACK_SIZE);

    void* stack = &taskman.stack[taskman.stack_offset];
    taskman.stack_offset += stack_sz;

    coro_init(stack, stack_sz, coro_fn, arg);

    struct task_data* task_data = coro_data(stack);
    task_data->wait.handler = NULL;
    task_data->wait.arg = NULL;
    task_data->running = 0;

    taskman.tasks[taskman.tasks_count++] = stack;

    TASKMAN_RELEASE();
    return stack;
}

void taskman_loop() {
    while (1) {
        TASKMAN_LOCK();
        if (taskman.should_stop) {
            TASKMAN_RELEASE();
            break;
        }

        for (size_t i = 0; i < taskman.handlers_count; ++i) {
            if (taskman.handlers[i]->loop != NULL)
                taskman.handlers[i]->loop(taskman.handlers[i]);
        }

        size_t tasks_count = taskman.tasks_count;
        TASKMAN_RELEASE();

        for (size_t i = 0; i < tasks_count; ++i) {
            TASKMAN_LOCK();
            if (taskman.should_stop) {
                TASKMAN_RELEASE();
                return;
            }

            void* stack = taskman.tasks[i];
            struct task_data* task_data = coro_data(stack);

            int should_resume = 0;
            if (!task_data->running && !coro_completed(stack, NULL)) {
                struct taskman_handler* h = task_data->wait.handler;
                if (h == NULL || h->can_resume(h, stack, task_data->wait.arg)) {
                    task_data->running = 1;
                    task_data->wait.handler = NULL;
                    task_data->wait.arg = NULL;
                    should_resume = 1;
                }
            }
            TASKMAN_RELEASE();

            if (should_resume) {
                coro_resume(stack);

                TASKMAN_LOCK();
                task_data->running = 0;
                TASKMAN_RELEASE();
            }
        }
    }
}

void taskman_stop() {
    TASKMAN_LOCK();
    taskman.should_stop = 1;
    TASKMAN_RELEASE();
}

void taskman_register(struct taskman_handler* handler) {
    TASKMAN_LOCK();
    die_if_not(handler != NULL);
    die_if_not(taskman.handlers_count < TASKMAN_NUM_HANDLERS);

    taskman.handlers[taskman.handlers_count] = handler;
    taskman.handlers_count++;
    TASKMAN_RELEASE();
}

void taskman_wait(struct taskman_handler* handler, void* arg) {
    void* stack = coro_stack();
    struct task_data* task_data = (struct task_data*)coro_data(stack);

    TASKMAN_LOCK();
    if (handler != NULL && handler->on_wait != NULL) {
        if (handler->on_wait(handler, stack, arg)) {
            TASKMAN_RELEASE();
            return;
        }
    }

    task_data->wait.handler = handler;
    task_data->wait.arg = arg;
    TASKMAN_RELEASE();

    coro_yield();
}

void taskman_yield() {
    taskman_wait(NULL, NULL);
}

void taskman_return(void* result) {
    coro_return(result);
}
