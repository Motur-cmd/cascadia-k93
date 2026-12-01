/* sinegen RATE SECONDS HZ [AMP] -- S16_LE stereo sine on stdout, for
 * `sinegen 44100 5 440 | aplay -D hw:0,0 -f S16_LE -c 2 -r 44100` */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    int rate = argc > 1 ? atoi(argv[1]) : 44100;
    double secs = argc > 2 ? atof(argv[2]) : 5, hz = argc > 3 ? atof(argv[3]) : 440;
    int amp = argc > 4 ? atoi(argv[4]) : 12000;
    long n, total = (long)(secs * rate);
    int16_t f[2];

    for (n = 0; n < total; n++) {
        f[0] = f[1] = (int16_t)(amp * sin(2 * M_PI * hz * n / rate));
        if (fwrite(f, sizeof f, 1, stdout) != 1)
            return 1;
    }
    return 0;
}
