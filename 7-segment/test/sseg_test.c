#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

int main(void)
{
    int fd;
    int input;
    uint8_t floor = 1;

    fd = open("/dev/7segment", O_WRONLY);

    if(fd < 0){
        perror("open");
        return 1;
    }

    // 1층부터 시작
    write(fd, &floor, 1);

    while(1){

        printf("이동층 입력 (1~2): ");

        if(scanf("%d", &input) != 1)
            break;

        if(input != 1 && input != 2){
            printf("잘못된 층\n");
            continue;
        }

        if(floor == input){
            printf("현재 층\n");
            continue;
        }

        if(input > floor)
            printf("상승 중...\n");
        else
            printf("하강 중...\n");

        // 엘리베이터 이동 시간
        sleep(2);

        floor = (uint8_t)input;

        // 7 Segment 3개에 현재 층 출력
        if(write(fd, &floor, 1) != 1){
            perror("write");
            break;
        }

        printf("%d층 도착!\n", floor);
    }

    close(fd);

    return 0;
}
