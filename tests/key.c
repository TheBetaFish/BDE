/* SPDX-License-Identifier: 0BSD */
/* What a Wi-Fi password and a network's name make together, for net.sh */
#include <stdio.h>
#include <string.h>

#include "../src/desk.h"
#include "../src/net.h"

int
main(int argc, char **argv)
{
	uint8_t key[32];
	int i;

	if (argc != 3)
		return 2;
	net_key(argv[1], argv[2], strlen(argv[2]), key);
	for (i = 0; i < 32; i++)
		printf("%02x", key[i]);
	putchar('\n');
	return 0;
}
