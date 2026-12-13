/* Test only (not part of the codelab): the error cases of the voter's devctl interface, as seen by a client. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "voter.h"
int main(void)
{
    int fd = open(VOTER_PATH, O_RDWR), fd2 = open(VOTER_PATH, O_RDWR);
    if (fd == -1 || fd2 == -1) {
        perror("open");
        return 1;
    }
    voter_hello_t h = { 0, getpid(), 1 };
    voter_vote_t v = { 0, VOTE_GO };
    int e1 = devctl(fd, DCMD_VOTER_VOTE, &v, sizeof v, NULL);
    int e2 = devctl(fd, DCMD_VOTER_HELLO, &h, sizeof h, NULL);
    int e3 = devctl(fd2, DCMD_VOTER_HELLO, &h, sizeof h, NULL);
    h.channel = 7;
    int e4 = devctl(fd2, DCMD_VOTER_HELLO, &h, sizeof h, NULL);
    int e5 = devctl(fd, __DIOT(_DCMD_MISC, 0x77, int), &v, sizeof v, NULL);
    printf("vote before hello: %s\nhello A: %s\nhello A from a second open: %s\nhello channel 7: %s\nunknown command: %s\n", strerror(e1), strerror(e2), strerror(e3), strerror(e4), strerror(e5));
    return !(e1 == EPERM && e2 == EOK && e3 == EBUSY && e4 == EINVAL && e5 == ENOTTY);
}
