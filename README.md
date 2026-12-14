# Distance Pattern Game | 거리 패턴 기억력 게임

Raspberry Pi 5 기반 Embedded Linux 교육 프로젝트 · v4.0

3색 LED 패턴을 기억하고 초음파 센서 앞에서 손의 위치를 조절하여 1초마다 색상을 입력하는 비접촉 기억력·순발력 게임이다. 기존 교육용 플랫폼 드라이버를 재사용하고 필요한 기능을 확장하였다. GUI 없이 터미널과 하드웨어로 동작한다.

## 프로젝트 결과

- 3단계, 총 12개 입력, 최고 1,200점
- 사용자 실물 테스트에서 정상 클리어 및 센서 스레드 종료 확인
- Raspberry Pi 재부팅 후 `setup.sh`로 초기 설정 및 게임 실행 성공 (2026-12-14)

## 게임 방법

| 색 | 입력값 | 센서와 손 사이 거리 |
|---|---:|---|
| 🔴 빨강 | 1 | 5cm 이상 ~ 15cm 미만 |
| 🟡 노랑 | 2 | 15cm 이상 ~ 30cm 미만 |
| 🟢 초록 | 3 | 30cm 이상 ~ 45cm 이하 |

범위 밖 거리 및 오류/오래된 측정값은 무효(0)이다. KEY로 시작 후 LED 패턴을 기억한다. 각 입력은 1초마다 자동으로 등록되고 부저가 울린다. 단계 전체 입력 후 정답을 비교하며 하나라도 다르면 종료한다.

| 단계 | 패턴 길이 | 입력당 시간 | 통과 점수 | 누적 점수 |
|---|---:|---:|---:|---:|
| 1 | 3 | 1초 | 300 | 300 |
| 2 | 4 | 1초 | 400 | 700 |
| 3 | 5 | 1초 | 500 | 1,200 |

LED 400ms ON / 300ms OFF, 단계 사이 3초 대기.

## 시스템 구조

```mermaid
flowchart TD
    P["start / launcher.c"] -->|fork + execl| M["distance_game / main thread"]
    M -->|pthread_create| S["sensor_thread"]
    S --> D["공유 거리 / 시각 / 실행 상태"]
    D -->|mutex로 보호| M
    M -->|read / ioctl| L["devtest.ko / LED + KEY"]
    M -->|ioctl| B["buzzertest.ko / PWM 부저"]
    S -->|ioctl| H["hcsr04test.ko / 초음파 센서"]
    M -.->|종료 / waitpid| P
```

## 사용 기술

| 영역 | 주요 기술 |
|---|---|
| 프로세스 | fork, execl, waitpid |
| 시그널 | SIGINT/SIGTERM, sigaction, signal, pthread_sigmask |
| 스레드 | pthread_create, pthread_join, pthread_mutex |
| 커널 | atomic_t, Wait Queue, timeout, Character / Platform Driver |
| 하드웨어 | Device Tree Overlay, GPIO, IRQ, PWM, ioctl |
| 시간 관리 | CLOCK_MONOTONIC, clock_nanosleep, nanosleep |
| 빌드 | GCC, Makefile, Bash 초기 설정 스크립트 |

상세한 함수, 변수, 하드웨어 핀 및 검증 내역: [SW 상위설계서](docs/PROJECT_PLAN.md).

## 실행 방법

Raspberry Pi 5와 대응 커널 헤더, gcc, aarch64-linux-gnu-gcc, make, dtoverlay가 필요하다. 하드웨어 연결 및 Echo 전압 분압은 상위설계서를 참조한다.

프로젝트를 압축 해제한 실제 경로의 `app` 폴더에서 실행한다.

```bash
cd app
bash setup.sh
sudo ./start
```

`setup.sh`는 재부팅 직후 드라이버와 노드가 없는 상태에서 한 번만 실행한다. 이미 설정된 상태에서는 `sudo ./start`만 실행한다. APP 수정 후에는 `make`를 실행한다. Ctrl+C로 중도 종료한다.

## 저장소 구조

```text
app/                 # main.c, launcher.c, game_ioctl.h, Makefile, setup.sh
drivers/led_key/     # LED / KEY 드라이버
drivers/sensor/      # 초음파 센서 드라이버
drivers/buzzer/      # PWM 부저 드라이버
docs/PROJECT_PLAN.md # SW 상위설계서
docs/DEV_LOG.md      # 구현 및 학습 기록
README.md
```

## 개발 기록

[개발 및 학습 기록](docs/DEV_LOG.md)에서 기능 변경, 문제 해결과 테스트 결과를 관리한다.

## 검증 범위 및 참고

기존 교육 예제 EX15-01, EX90-01, EX90-02 기반. 예제 소스의 공개 재배포 가능 여부는 확인되지 않아 저장소는 비공개 사용을 권장한다. 센서 무응답 timeout의 의도적 실물 시험과 start 경유 Ctrl+C 재검증은 별도 확인 대상으로 남긴다. 자동 재시작, 커널 타이머/워크큐, threaded IRQ는 구현하지 않았다.
