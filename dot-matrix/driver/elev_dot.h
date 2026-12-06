/*
 * elev_dot.h - 도트매트릭스 드라이버와 응용 프로그램이 같이 쓰는 정의
 * (드라이버 elev_dot.c, 시연 dottest.c, 통합 앱 elevator가 모두 이 파일을 include)
 */
#ifndef ELEV_DOT_H
#define ELEV_DOT_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#else
#include <sys/ioctl.h>
#endif

#define ELEV_DOT_DEV    "/dev/elev_dot"
#define ELEV_DOT_ROWS   8               /* 매트릭스 하나 = 8바이트 (한 바이트 = 한 행) */
#define ELEV_DOT_MAX    3               /* IN, OUT1, OUT2 */

#define ELEV_DOT_MAGIC  0xBD
#define ELEV_DOT_CLEAR  _IO(ELEV_DOT_MAGIC, 0)   /* 전부 끄기 */
#define ELEV_DOT_FILL   _IO(ELEV_DOT_MAGIC, 1)   /* 전부 켜기 (점 불량 확인용) */

#endif
