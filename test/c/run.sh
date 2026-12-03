#!/bin/sh
# Host-compiles the pure C logic and runs its tests.
set -e
cd "$(dirname "$0")"
cc -std=c11 -Wall -Wextra -Werror -Wshadow -fsanitize=address,undefined -g \
  -I../../src/c level_logic_test.c ../../src/c/level_logic.c -o level_logic_test.out
./level_logic_test.out
cc -std=c11 -Wall -Wextra -Werror -Wshadow -fsanitize=address,undefined -g \
  -I../../src/c text_util_test.c ../../src/c/text_util.c -o text_util_test.out
./text_util_test.out
cc -std=c11 -Wall -Wextra -Werror -Wshadow -fsanitize=address,undefined -g \
  -Ishim -I../../src/c model_test.c -o model_test.out
./model_test.out
cc -std=c11 -Wall -Wextra -Wno-unused-parameter -Werror -Wshadow -fsanitize=address,undefined -g \
  -DSHIM_COMM=1 -Ishim -I../../src/c comm_test.c ../../src/c/comm.c ../../src/c/model.c ../../src/c/perf.c ../../src/c/text_util.c -o comm_test.out
./comm_test.out
