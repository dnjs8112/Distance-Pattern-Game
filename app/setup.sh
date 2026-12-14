#!/bin/bash
set -e

# LED, KEY 드라이버 설정
cd ../drivers/led_key
make
sudo dtoverlay -d . my-pdev
sudo insmod devtest.ko

# 초음파 센서 드라이버 설정
cd ../sensor
make
sudo dtoverlay -d . my-hcsr04
sudo insmod hcsr04test.ko

# 부저 드라이버 설정
cd ../buzzer
make
sudo dtoverlay -d . my-buzzer
sudo insmod buzzertest.ko

# 디바이스 파일 생성
sudo mknod /dev/mydev c 120 0
sudo mknod /dev/mydev1 c 120 1
sudo mknod /dev/mydev2 c 120 2
sudo mknod /dev/mydev3 c 120 3
sudo mknod /dev/myhcsr04 c 120 4
sudo mknod /dev/mybuzzer c 120 8

# APP 빌드
cd ../../app
make

echo "Setup complete."