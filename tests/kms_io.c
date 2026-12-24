// Exercise the PID 1 transport with ordinary pipes, without opening a device.
#define main kms_boot
#include "../platform/kms_init.c"
#undef main
#include <assert.h>

int main(void) {
    int ev[2], keys[2], output[2];
    assert(!pipe(ev) && !pipe(keys) && !pipe(output));
    assert(!fcntl(keys[1], F_SETFL, O_NONBLOCK));
    g_from = output[0];
    struct input_queue q = { .devices = {{ev[0], POLLIN, 0}}, .count = 1, .out = keys[1] };
    pthread_t input;
    assert(!pthread_create(&input, NULL, input_loop, &q));
    struct input_event events[32] = {0};
    for (int i = 0; i < 32; ++i)
        events[i] = (struct input_event){ .type = EV_KEY, .code = KEY_A + (i % 9), .value = 1 };
    assert(write(ev[1], events, sizeof(events)) == sizeof(events));
    // Hold the renderer after a partial reply. Input must still drain in order.
    char hdr[5];
    assert(write(output[1], "rg", 2) == 2);
    int64_t until = now_ms() + 80;
    assert(reply(hdr, sizeof(hdr), until) < 0 && now_ms() >= until);
    assert(!fcntl(keys[0], F_SETFL, O_NONBLOCK));
    for (int i = 0; i < 32; ++i) {
        uint16_t code;
        assert(read(keys[0], &code, sizeof(code)) == sizeof(code) && code == events[i].code);
    }
    struct input_event stop = { .type = EV_SYN, .code = SYN_DROPPED };
    assert(write(ev[1], &stop, sizeof(stop)) == sizeof(stop));
    assert(!pthread_join(input, NULL));
    assert(read(keys[0], hdr, 1) == 0);
    puts("KMS transport OK (32 ordered keys, partial frame timeout, lost device events cancel input)");
}
