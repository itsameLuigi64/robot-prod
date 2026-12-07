// A. Sheaff 2023/01/05
// Liam Wilmot 2026/11/30
#include <stdio.h>
#include <stdint.h>
#include "pico/stdio.h"
#include "pico/stdio/driver.h"
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "hardware/adc.h"
#include "pico/binary_info.h"
#include "pico/multicore.h"
#include "sensors-tft.h"
#include "motors.h"

//Uses 2 Vexta PX245-02B-C8 Stepper Motors With a 1.8 deg angle step

typedef enum {
    FOLLOWING,
    TURNING,
    REALIGNING
} robot_state_t;

typedef enum {
    TURN_LEFT,
    TURN_RIGHT
} turn_direction_t;

// Entry point
int main(void)
{
	uint32_t i;		// Counter
	int32_t left_read;
    int32_t right_read;
    int32_t front_read;

	int32_t err;	// Left - Right error
	int32_t correction;

	struct motion motors={	//	Initial periods for all motors
		.tlper=10000,
		.trper=10000,
		.lper=10000,
		.rper=10000
	};

	const int32_t FORWARD_SPEED = 3500;
    const int32_t REALIGN_SPEED = 5500;

    // Sensor thresholds
    const int32_t front_corner = 2200;
    const int32_t FRONT_CLEAR_THRESHOLD = 900;

    const int32_t SIDE_OPEN_THRESHOLD = 1000;
    const int32_t SIDE_WALL_THRESHOLD = 900;

    // Motor periods while turning
    const int32_t TURN_FAST_PERIOD = 3200;
    const int32_t TURN_SLOW_PERIOD = 8000;

    // Maximum steering correction while following
    const int32_t MAX_CORRECTION = 700;

	robot_state_t state = FOLLOWING;
    turn_direction_t turn_direction = TURN_LEFT;
	uint8_t aligned_samples = 0;

	// ****  INITIALIZE the Robot ****

	// Setup so we can print motor values on the TFT
	dmotors=&motors;

	// Setup stdio - stdio_init_all() directs to USB CDC
	// stdio_set_driver_enabled() sets up the TFT for stdout
	// No stdin is set up with the TFT
	stdio_init_all();
	//stdio_set_driver_enabled(&stdio_tft, true);

	// Allow the USB to enumerate
	sleep_ms(1000);

	// Regulator in PWM mode
	gpio_init(23);
	gpio_put(23,1);
	gpio_set_dir(23,GPIO_OUT);

	// Onboard LED GP25
	gpio_init(25);
	gpio_put(25,0);
	gpio_set_dir(25,GPIO_OUT);

	// PWM IR LEDs GP22
	// Not used

	// External LED GP08
	gpio_init(8);
	gpio_put(8,0);
	gpio_set_dir(8,GPIO_OUT);

	// MUX GP12-GP14
	// 000 is right front
	// 001 is left  front
	// 010 is left
	// 011 is right
	gpio_init(12);
	gpio_init(13);
	gpio_init(14);
	gpio_put(12,0);
	gpio_put(13,0);
	gpio_put(14,0);
	gpio_set_dir(12,GPIO_OUT);
	gpio_set_dir(13,GPIO_OUT);
	gpio_set_dir(14,GPIO_OUT);

	// Launch core1 to display data and update sensors
	multicore_launch_core1(sensors_display);

	// Motors Left GP00-GP03 Right GP04-GP07
	for (i=0;i<8;i++) {
		gpio_init(i);
		gpio_put(i,0);
		gpio_set_dir(i,GPIO_OUT);
	}

	// Use GP09 & GP10 for step timing
	gpio_set_function(9,GPIO_FUNC_PWM);	// Channel 4B
	gpio_set_function(10,GPIO_FUNC_PWM);	// Channel 5A
	motors.slice9 = pwm_gpio_to_slice_num(9);	// Left Motor
	motors.slice10 = pwm_gpio_to_slice_num(10);	// Right Motor
	pwm_clear_irq(motors.slice9);	// Clear old interrupts
	pwm_clear_irq(motors.slice10);
	irq_set_exclusive_handler(PWM_IRQ_WRAP,pwm_isr);	// Set handler
	irq_set_enabled(PWM_IRQ_WRAP,true);	// Enable interrupt - global
	pwm_set_irq_mask_enabled((1<<motors.slice9)|(1<<motors.slice10),true);	// Enable interrup - local
	pwm_set_wrap(motors.slice9, motors.lper);	// Set initial period
	pwm_set_wrap(motors.slice10, motors.rper);
	pwm_set_chan_level(motors.slice9, PWM_CHAN_B, 250);	// High time doesn't really matter
	pwm_set_chan_level(motors.slice10, PWM_CHAN_A, 250);
	pwm_set_clkdiv_int_frac4(motors.slice9,255,0);	// Prescale by 255
	pwm_set_clkdiv_int_frac4(motors.slice10,255,0);


	// Wait for sensor data to be ready
	sleep_ms(1000);

	// Wait for both front sensors to be close
	// Waive hand in front of front sensors to start robot
	while (front<400) {
	}

	// Delay before takeoff
	sleep_ms(1000);

	// Turn on PWM
	pwm_set_enabled(motors.slice9, true);
	pwm_set_enabled(motors.slice10, true);
	
	// Stepper motor is 200 steps/rev
	// Wheel Diameter is 2.111 inches
	// Wheel base is 5.3"
	// Pico is clocked at 125 MHz
	// PWM are prescaled at 255 (divide)
	// And then by the PWM count
	// At higher speed the motors/wheels appear to slip causing large turn radii
	// Max period/step is 3000 and Min period/step is 10000

	//Ideas:
	// 1. Use a PID controller to adjust the motor speeds based on the sensor readings.
	// 2. Implement a state machine to handle different scenarios (e.g., turning, stopping, moving forward) based on the sensor inputs.
	// 3. For instance, if the left or right sensor is reading a low value(far away from wall),
	// the robot could execute a turn towards that direction right turn towards that direction, 
	// until the front sensor is reading a low value (wall is far away), then move forward.
	
	// Prepare to move out of the gate quickly
    motors.tlper = FORWARD_SPEED;
    motors.trper = FORWARD_SPEED;

	// *** ALL LOGIC AND CONTROL IN THIS while LOOP ****
	while (true) {
		left_read = left;
        right_read = right;
        front_read = front; //front sensor reading
        err = left_read - right_read; //left - right error

		switch (state) {
                case FOLLOWING:
                    // Detect a wall at the end of the corridor
                    if (front_read >= front_corner) {
                        // Determine which direction is open.
                        // Lower readings indicate more open space.
                    	if (left_read < SIDE_OPEN_THRESHOLD) {
                            turn_direction = TURN_LEFT;
                        } else if (right_read < SIDE_OPEN_THRESHOLD) {
                            turn_direction = TURN_RIGHT;
                        } 
						// else {
                        //     // No opening detected.// Stop rather than drive into the wall.
                        //     stop(&motors);
                        // }
                        state = TURNING;
                    }
                    else {
                        // pos error means left wall is closer -> steer right
                        // neg error means right wall is closer -> steer left
                        correction = err / 3;
                        if (correction > MAX_CORRECTION) {
                            correction = MAX_CORRECTION;
                        }
                        if (correction < -MAX_CORRECTION) {
                            correction = -MAX_CORRECTION;
                        }
                        motors.tlper = FORWARD_SPEED - correction;
                        motors.trper = FORWARD_SPEED + correction;
                    }
                    break;
                case TURNING:
                    // Make a forward arc toward the opening.
                    // Smaller motor period = faster mot
                    if (turn_direction == TURN_LEFT) {
                        motors.tlper = TURN_SLOW_PERIOD;
                        motors.trper = TURN_FAST_PERIOD;
                    } else {
                        motors.tlper = TURN_FAST_PERIOD;
                        motors.trper = TURN_SLOW_PERIOD;
                    }
                    // When the front sensor sees open space,
                    // transition to realignment.
                    if (front_read <= FRONT_CLEAR_THRESHOLD) {
                        state = REALIGNING;
                        aligned_samples = 0;
                    }
                    break;
                case REALIGNING:
                    // Move forward slowly while looking for
                    // the walls of the new corridor.
                    motors.tlper = REALIGN_SPEED;
                    motors.trper = REALIGN_SPEED;
                    if (left_read >= SIDE_WALL_THRESHOLD &&
                        right_read >= SIDE_WALL_THRESHOLD) {
                        if (aligned_samples < 3) { //wait for a couple of samples from the sensors
                            aligned_samples++;
                        }
                    } else {
                        aligned_samples = 0;
                    }
                    if (aligned_samples >= 3) {
                        state = FOLLOWING;
                    }
                    break;
            }
		// // Stop if front sensor is too close
		// if (front>3800) {
		// 	stop(&motors);
		// }
		
		// Update left motor - DO NOT MODIFY
		if (lupdate) {
			lupdate=0;
			motors.lper=mupdate(motors.tlper,motors.lper,motors.slice9);
		}
		// Update right motor - DO NOT MODIFY
		if (rupdate) {
			rupdate=0;
			motors.rper=mupdate(motors.trper,motors.rper,motors.slice10);
		}
	}
}
