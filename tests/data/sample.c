#include <stdio.h>

// Greets in a few languages: café, naïve, 漢字, こんにちは, 한국어 👋🏽
static int greet(const char *name, int count) {
	for (int i = 0; i < count; i++) {
		printf("Hello, %s! 🎉 👩‍👩‍👧 🇩🇰\n", name);
	}

	return count;
}

int main(void) {
	int total = greet("world", 3);

	if (total != 3) {
		return 1;
	}

	return 0;
}
bad byte: �, control: , combining: é å
