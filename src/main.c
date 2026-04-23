#include <stdio.h>

#include "commands.h"
#include "fat32.h"

int main(int argc, char *argv[]) {
    Fat32Image fs;

    if (argc != 2) {
        fprintf(stderr, "Usage: %s <fat32 image>\n", argv[0]);
        return 1;
    }

    if (!fat32_mount(&fs, argv[1])) {
        return 1;
    }

    run_shell(&fs);
    fat32_unmount(&fs);
    return 0;
}
