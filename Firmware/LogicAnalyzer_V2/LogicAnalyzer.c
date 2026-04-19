#include "LogicAnalyzer_Board_Settings.h"

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "hardware/clocks.h"
#include "hardware/flash.h"
#include "hardware/vreg.h"
#include "pico/multicore.h"
#include "LogicAnalyzer.pio.h"
#include "LogicAnalyzer_Structs.h"
#include "LogicAnalyzer_Capture.h"
#include "hardware/structs/syscfg.h"
#include "hardware/structs/systick.h"
#include "tusb.h"
#include "pico/unique_id.h"
#include "pico/bootrom.h"

#define INIT_LED() {\
                        gpio_init(LED_IO); \
                        gpio_set_dir(LED_IO, GPIO_OUT); \
                    }
#define LED_ON() gpio_put(LED_IO, 1)
#define LED_OFF() gpio_put(LED_IO, 0)

//Buffer used to store received data
uint8_t messageBuffer[128];
//Position in the buffer
uint8_t bufferPos = 0;
//Capture status
bool capturing = false;

bool blink = false;
uint32_t blinkCount = 0;

//Capture request pointer
CAPTURE_REQUEST* req;

/// @brief Sends a response message to the host application in string mode
/// @param response The message to be sent (null terminated)
void sendResponse(const char* response)
{
    printf(response);
}

/// @brief Transfer a buffer of data through USB using the TinyUSB CDC functions
/// @param data Buffer of data to transfer
/// @param len Length of the buffer
void cdc_transfer(unsigned char* data, int len)
{

    int left = len;
    int pos = 0;

    while(left > 0)
    {
        int avail = (int) tud_cdc_write_available();

        if(avail > left)
            avail = left;

        if(avail)
        {
            int transferred = (int) tud_cdc_write(data + pos, avail);
            tud_task();
            tud_cdc_write_flush();

            pos += transferred;
            left -= transferred;
        }
        else
        {
            tud_task();
            tud_cdc_write_flush();
            if (!tud_cdc_connected())
                break;
        }
    }
}

/// @brief Processes data received from the host application
/// @param data The received data
/// @param length Length of the data
void processData(uint8_t* data, uint length)
{
    for(uint pos = 0; pos < length; pos++)
    {
        //Store char in buffer and increment position
        messageBuffer[bufferPos++] = data[pos];

        //If we have stored the first byte and it is not 0x55 restart reception
        if(bufferPos == 1 && messageBuffer[0] != 0x55)
            bufferPos = 0;
        else if(bufferPos == 2 && messageBuffer[1] != 0xAA) //If we have stored the second byte and it is not 0xAA restart reception
            bufferPos = 0;
        else if(bufferPos >= 256) //Have we overflowed the buffer? then inform to the host and restart reception
        {
            sendResponse("ERR_MSG_OVERFLOW\n");
            bufferPos = 0;
        }
        else if(bufferPos > 2) //Try to parse the data
        {
            if(messageBuffer[bufferPos - 2] == 0xAA && messageBuffer[bufferPos - 1] == 0x55) //Do we have the stop condition?
            {

                //Yes, unescape the buffer,
                int dest = 0;

                for(int src = 0; src < bufferPos; src++)
                {
                    if(messageBuffer[src] == 0xF0)
                    {
                        messageBuffer[dest] = messageBuffer[src + 1] ^ 0xF0;
                        src++;
                    }
                    else
                        messageBuffer[dest] = messageBuffer[src];

                    dest++;
                }

                switch(messageBuffer[2]) //Check the command we received
                {

                    case 0: //ID request

                        if(bufferPos != 5) //Malformed message?
                            sendResponse("ERR_UNKNOWN_MSG\n");
                        else
                        {
                            sendResponse("LOGIC_ANALYZER_"BOARD_NAME"_"FIRMWARE_VERSION"\n");

                            char msg[64];

                            sprintf(msg, "FREQ:%d\n", MAX_FREQ);
                            sendResponse(msg);
                            sprintf(msg, "BLASTFREQ:%d\n", MAX_BLAST_FREQ);
                            sendResponse(msg);
                            sprintf(msg, "BUFFER:%d\n", CAPTURE_BUFFER_SIZE);
                            sendResponse(msg);
                            sprintf(msg, "CHANNELS:%d\n", MAX_CHANNELS);
                            sendResponse(msg);
                        }
                        break;

                    case 1: //Capture request

                        req = (CAPTURE_REQUEST*)&messageBuffer[3]; //Get the request pointer

                        bool started = false;

                        #ifdef SUPPORTS_COMPLEX_TRIGGER

                            if(req->triggerType == 1) //Start complex trigger capture
                                started = StartCaptureComplex(req->frequency, req->preSamples, req->postSamples, (uint8_t*)&req->channels, req->channelCount, req->trigger, req->count, req->triggerValue, req->captureMode);
                            else if(req->triggerType == 2) //start fast trigger capture
                                started = StartCaptureFast(req->frequency, req->preSamples, req->postSamples, (uint8_t*)&req->channels, req->channelCount, req->trigger, req->count, req->triggerValue, req->captureMode);
                            else if(req->triggerType == 3)
                                started = StartCaptureBlast(req->frequency, req->postSamples, (uint8_t*)&req->channels, req->channelCount, req->trigger, req->inverted, req->captureMode);
                            else //Start simple trigger capture
                                started = StartCaptureSimple(req->frequency, req->preSamples, req->postSamples, req->loopCount, req->measure, (uint8_t*)&req->channels, req->channelCount, req->trigger, req->inverted, req->captureMode);

                        #else

                            if(req->triggerType == 1 || req->triggerType == 2)
                            {
                                sendResponse("CAPTURE_ERROR\n");
                                break;
                            }
                            else if(req->triggerType == 3)
                                started = StartCaptureBlast(req->frequency, req->postSamples, (uint8_t*)&req->channels, req->channelCount, req->trigger, req->inverted, req->captureMode);
                            else //Start simple trigger capture
                                started = StartCaptureSimple(req->frequency, req->preSamples, req->postSamples, req->loopCount, req->measure, (uint8_t*)&req->channels, req->channelCount, req->trigger, req->inverted, req->captureMode);

                        #endif

                        if(started) //If started successfully inform to the host
                        {
                            sendResponse("CAPTURE_STARTED\n");
                            capturing = true;
                        }
                        else
                            sendResponse("CAPTURE_ERROR\n"); //Else notify the error

                        break;

                    case 2:
                    case 3:

                        sendResponse("ERR_UNSUPPORTED\n");
                        break;

                    case 4:

                        sendResponse("RESTARTING_BOOTLOADER\n");
                        sleep_ms(1000);
                        reset_usb_boot(0, 0);
                        break;

                    case 5:

                        blink = true;
                        blinkCount = 0;
                        sendResponse("BLINKON\n");
                        break;

                    case 6:

                        blink = false;
                        blinkCount = 0;
                        sendResponse("BLINKOFF\n");
                        LED_ON();
                        break;

                    default:

                        sendResponse("ERR_UNKNOWN_MSG\n"); //Unknown message
                        break;

                }

                bufferPos = 0; //Reset buffer position
            }
        }

    }

    //PROTOCOL EXPLAINED:
    //
    //The protocol is very basic, it receives binary frames and sends strings terminated by a carriage return.
    //
    //Each binary frame has a start and an end condition, being these two secuences of two bytes:
    // start condition: 0x55 0xAA
    // stop condition: 0xAA 0x55
    //
    //This kind of framing can cause problems if the packets contain the frame condition bytes, there needs to be implemented
    //a scape character to avoid this.The char 0xF0 is used as escape character. Escaping is done by XOR'ing the scape character
    //with the scaped char. For example, if we need to send 0xAA we would send { 0xF0, 0x5A }, which is 0xAA XOR 0xF0 = 0x5A.
    //In case of sending the scape char we would send { 0xF0, 0x00 }.
    //
    //Inside each frame we have a command byte and additional data. Based on the command a binary struct will be deserialized
    //from the buffer. Right now the protocol has only two commands: ID request and capture request. ID request does not
    //have any data, but the capture request has a CAPTURE_REQUEST struct as data.
}

/// @brief Receive and process USB data from the host application
/// @param skipProcessing If true the received data is not processed (used for cleanup)
/// @return True if anything is received, false if not
bool processUSBInput(bool skipProcessing)
{
    //Try to get char
    uint data = getchar_timeout_us(0);

    //Timeout? Then leave
    if(data == PICO_ERROR_TIMEOUT)
        return false;

    uint8_t filteredData = (uint8_t)data;

    if(!skipProcessing)
        processData(&filteredData, 1);

    return true;

}

/// @brief Process input data from the host application if it is available
void processInput()
{
    processUSBInput(false);
}

/// @brief Processes input data from the host application to check if there is any cancel capture request
/// @return True if there was input data
bool processCancel()
{
    return processUSBInput(true);
}

/// @brief Main app loop
/// @return Exit code
int main()
{
    set_sys_clock_khz(200000, true);

    //Enable systick using CPU clock
    systick_hw->csr = 0x05;

    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);

    uint16_t delay = 0;

    for(int buc = 0; buc < PICO_UNIQUE_BOARD_ID_SIZE_BYTES; buc++)
        delay += id.id[buc];

    delay = (delay & 0x3ff) + ((delay & 0xFC00) >> 6);

    sleep_ms(delay);

    //Initialize USB stdio
    stdio_init_all();

    //A bit of delay, if the program tries to send data before Windows has identified the device it may crash
    sleep_ms(1000);

    //Clear message buffer
    memset(messageBuffer, 0, 128);

    //Configure led
    INIT_LED();
    LED_ON();

    while(1)
    {
        //Are we capturing?
        if(capturing)
        {
            //Is the PIO units still working?
            if(!IsCapturing())
            {
                //Retrieve the capture buffer and get info about it.
                uint32_t length, first;
                CHANNEL_MODE mode;
                uint8_t* buffer = GetBuffer(&length, &first, &mode);

                uint8_t stampsLength;
                volatile uint32_t* timestamps = GetTimestamps(&stampsLength);

                //Send the data to the host
                uint8_t* lengthPointer = (uint8_t*)&length;

                //Send capture length
                sleep_ms(100);

                cdc_transfer(lengthPointer, 4);

                sleep_ms(100);

                //Tanslate sample numbers to byte indexes, makes easier to send data
                switch(mode)
                {
                    case MODE_16_CHANNEL:
                        length *= 2;
                        first *= 2;
                        break;
                    case MODE_24_CHANNEL:
                        length *= 4;
                        first *= 4;
                        break;
                }

                if(first + length > CAPTURE_BUFFER_SIZE)
                {
                    cdc_transfer(buffer + first, CAPTURE_BUFFER_SIZE - first);
                    cdc_transfer(buffer, (first + length) - CAPTURE_BUFFER_SIZE);
                }
                else
                    cdc_transfer(buffer + first, length);

                cdc_transfer(&stampsLength, 1);

                if(stampsLength > 1)
                    cdc_transfer((unsigned char*)timestamps, stampsLength * 4);

                //Done!
                capturing = false;
            }
            else
            {
                LED_OFF();
                sleep_ms(1000);

                //Check for cancel request
                if(processCancel())
                {
                    //Stop capture
                    StopCapture();
                    capturing = false;
                    LED_ON();
                }
                else
                {
                    LED_ON();
                    #ifdef SUPPORTS_COMPLEX_TRIGGER
                    check_fast_interrupt();
                    #endif
                    sleep_ms(1000);
                }
            }
        }
        else
        {
            if(blink)
            {
                if(blinkCount++ == 200000)
                {
                    LED_OFF();
                }
                else if(blinkCount == 400000)
                {
                    LED_ON();
                    blinkCount = 0;
                }
            }

            processInput(); //Read incomming data
        }
    }

    return 0;
}
