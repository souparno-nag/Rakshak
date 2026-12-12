/* M0 smoke test: proves the qcc -> deploy -> run-on-target path works. */
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "-h") == 0) {
        printf("usage: hello [-h]\nPrints a greeting from the target.\n");
        return 0;
    }
    printf("Rakshak M0: hello from QNX\n");
    return 0;
}
