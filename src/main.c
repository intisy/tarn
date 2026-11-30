#include "command.h"

int main(int argument_count, char **arguments) {
    return command_dispatch(argument_count, arguments);
}
