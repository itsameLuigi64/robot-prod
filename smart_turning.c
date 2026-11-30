// Liam Wilmot 11/19/2026
#include "motors.h"
#include "sensors-tft.h"
#include "pico/stdio.h"
#include "pico/stdio/driver.h"
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "hardware/adc.h"
#include "pico/binary_info.h"
#include <stdio.h>

int turn_speed = 5000;

void turn_left(struct motion *motors)
{   
    while (front < 500){
        motors->tlper=turn_speed+5*200;
        motors->trper=turn_speed;
    }
}

void turn_right(struct motion *motors)
{   
    while (front < 500){
        motors->tlper=turn_speed;
        motors->trper=turn_speed+5*200;
    }
}

