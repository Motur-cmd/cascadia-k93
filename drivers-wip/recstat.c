/* recstat FILE -- S16_LE stereo raw: per-channel min/max/mean abs, and how many samples are 0 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
int main(int c, char **v) {
	FILE *f = fopen(v[1], "rb"); int16_t s[2]; long n = 0, z[2] = {0,0}; int mn[2] = {32767,32767}, mx[2] = {-32768,-32768}; double a[2] = {0,0};
	if (!f) return 1;
	while (fread(s, 4, 1, f) == 1) { for (int i = 0; i < 2; i++) { if (s[i] < mn[i]) mn[i] = s[i]; if (s[i] > mx[i]) mx[i] = s[i]; a[i] += abs(s[i]); if (!s[i]) z[i]++; } n++; }
	printf("%ld frames; L min %d max %d mean|x| %.1f zeros %ld; R min %d max %d mean|x| %.1f zeros %ld\n", n, mn[0], mx[0], n ? a[0]/n : 0, z[0], mn[1], mx[1], n ? a[1]/n : 0, z[1]);
	return 0;
}
