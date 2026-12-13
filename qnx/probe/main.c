/* N5: access probe for the security-policy demo. Opens each path read/write and reports the result; sends nothing (no HELLO, no vote),
 * so it can run next to a live braked. Run as another type with "on -T <type> -u <uid>:<gid> probe <path>". */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void usage(void)
{
    printf("usage: probe [-h] <path>...\n"
           "Opens each path with O_RDWR and prints ok or the errno. Exit status 0 if every open worked, 1 if one failed, 2 on bad usage.\n"
           "Used by scripts/rk_secpol_demo.sh: the same uid, with and without the security type atp_t, on /dev/rakshak/brake.\n");
}

int main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "-h") == 0) {
        usage();
        return argc < 2 ? 2 : 0;
    }
    int bad = 0;
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_RDWR);
        if (fd == -1) {
            int e = errno;
            printf("probe: uid %d open %s: REFUSED errno=%d (%s)\n", (int)getuid(), argv[i], e, strerror(e));
            bad = 1;
        } else {
            printf("probe: uid %d open %s: ok\n", (int)getuid(), argv[i]);
            close(fd);
        }
    }
    return bad;
}
