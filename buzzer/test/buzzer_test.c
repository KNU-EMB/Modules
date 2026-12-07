#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

int main(void)
{
    int fd;
    int input;

    uint8_t on = 1;
    uint8_t off = 0;

    fd = open("/dev/buzzer", O_WRONLY);

    if(fd < 0){
        perror("open");
        return 1;
    }

    while(1){

        printf("1: 부저 작동, 0: 종료\n");

        if(scanf("%d", &input) != 1)
            break;

        if(input == 0)
            break;

        if(input != 1)
            continue;

        // 부저 ON
        if(write(fd, &on, 1) != 1){
            perror("write");
            break;
        }

        printf("Buzzer ON\n");

        // 0.5초 대기
        usleep(500000);

        // 부저 OFF
        if(write(fd, &off, 1) != 1){
            perror("write");
            break;
        }

        printf("Buzzer OFF\n");
    }

    close(fd);

    return 0;
}