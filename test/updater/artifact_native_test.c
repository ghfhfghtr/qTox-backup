/* SPDX-License-Identifier: GPL-3.0-or-later */
#define main updater_main
#include "../../src/updater/updater.c"
#undef main
#include <assert.h>
int main(int argc, char** argv)
{
    assert(up_unicode_arguments(&argc, &argv));
    assert(argc == 7);
    assert(up_valid_program(argv[1]));
    assert(up_matches_hash(argv[1], argv[2]));
    assert(!up_matches_hash(argv[1], "0000000000000000000000000000000000000000000000000000000000000000"));
    assert(up_is_nsis(argv[3]));
    assert(!up_valid_program(argv[3]));
    assert(up_valid_program(argv[4]));
    assert(!up_is_nsis(argv[4]));
    char* update[] = {argv[0], argv[1], argv[5], "--replace", argv[6], argv[2]};
    assert(prepare_program_update(6, update) == 0);
    update[4] = "0000000000000000000000000000000000000000000000000000000000000000";
    assert(prepare_program_update(6, update) != 0);
    return 0;
}
