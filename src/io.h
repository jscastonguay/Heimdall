#ifndef HEIMDALL_IO_H
#define HEIMDALL_IO_H

#include <stdbool.h>

struct io_state {
    bool input_active;
    bool output_active;
};

int io_init(void);
int io_poll_input(void);
void io_get_state(struct io_state *state);
int io_set_output(bool active);

#endif
