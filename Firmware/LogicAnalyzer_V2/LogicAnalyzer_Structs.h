
#ifndef __ANALYZER_STRUCTS__
    #define __ANALYZER_STRUCTS__

    #include "pico/stdlib.h"


    //Capture request issued by the host computer
    typedef struct _CAPTURE_REQUEST
    {
        //Indicates tthe trigger type: 0 = edge, 1 = pattern (complex), 2 = pattern (fast)
        uint8_t triggerType;
        //Trigger channel (or base channel for pattern trigger)
        uint8_t trigger;
        
        //Union of the trigger characteristics (inverted or pin count)
        union
        {
            uint8_t inverted;
            uint8_t count;
        };

        //Trigger value of the pattern trigger
        uint16_t triggerValue;
        //Channels to capture
        uint8_t channels[24];
        //Channel count
        uint8_t channelCount;
        //Sampling frequency
        uint32_t frequency;
        //Number of samples stored before the trigger
        uint32_t preSamples;
        //Number of samples stored after the trigger
        uint32_t postSamples;
        //Number of capture loops
        uint8_t loopCount;
        //Measure burst times
        uint8_t measure;
        //Capture mode (0 = 8 channel, 1 = 16 channel, 2 = 24 channel)
        uint8_t captureMode;

    }CAPTURE_REQUEST;

#endif