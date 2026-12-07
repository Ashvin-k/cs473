#include <defs.h>
#include <taskman/semaphore.h>

#include <implement_me.h>

__global static struct taskman_handler semaphore_handler;


struct wait_data {
    struct taskman_semaphore* semaphore;
    int is_up; /* 0 for down, 1 for up */
};

static int impl(struct wait_data* wait_data) {
    struct taskman_semaphore* sem = wait_data->semaphore;

    if (wait_data->is_up) {
        if (sem->count < sem->max) {
            sem->count++;
            return 1;
        }
    } else {
        if (sem->count > 0) {
            sem->count--;
            return 1;
        }
    }

    return 0;
}

static int on_wait(struct taskman_handler* handler, void* stack, void* arg) {
    UNUSED(handler);
    UNUSED(stack);

    return impl((struct wait_data*)arg);
}

static int can_resume(struct taskman_handler* handler, void* stack, void* arg) {
    UNUSED(handler);
    UNUSED(stack);

    return impl((struct wait_data*)arg);
}

static void loop(struct taskman_handler* handler) {
    UNUSED(handler);
}

/* END SOLUTION */

void taskman_semaphore_glinit() {
    semaphore_handler.name = "semaphore";
    semaphore_handler.on_wait = &on_wait;
    semaphore_handler.can_resume = &can_resume;
    semaphore_handler.loop = &loop;

    taskman_register(&semaphore_handler);
}

void taskman_semaphore_init(
    struct taskman_semaphore* semaphore,
    uint32_t initial,
    uint32_t max
) {
    semaphore->count = initial;
    semaphore->max = max;
}

void __no_optimize taskman_semaphore_down(struct taskman_semaphore* semaphore) {
    struct wait_data wait_data = {
        .semaphore = semaphore,
        .is_up = 0
    };
    taskman_wait(&semaphore_handler, (void*)&wait_data);
}

void __no_optimize taskman_semaphore_up(struct taskman_semaphore* semaphore) {
    struct wait_data wait_data = {
        .semaphore = semaphore,
        .is_up = 1
    };
    taskman_wait(&semaphore_handler, (void*)&wait_data);
}
