#include <stddef.h>
#include <string.h>

#include "goldhen.h"

/*
 * FreeBSD-style syscall(2): rax = 0 (the "syscall" entry itself), the real
 * number in rdi, arguments in rsi / rdx. The kernel reports failure through the
 * carry flag, so that is what is read here - no errno, nothing from libc.
 */
static long gh_sys(long num, long a0, long a1)
{
	long          ret;
	unsigned char cf;

	__asm__ volatile("syscall\n\tsetc %1"
	                 : "=a"(ret), "=r"(cf)
	                 : "a"(0L), "D"(num), "S"(a0), "d"(a1)
	                 : "rcx", "r11", "memory");
	return cf ? -1 : ret;
}

uint32_t gh_version(void)
{
	long                    r = gh_sys(500, 0 /* GOLDHEN_SDK_CMD_VERSION */, 0);
	struct jailbreak_backup jb;

	if (r > 0)
		return (uint32_t)r;
	/* cmd 0 does not answer on every build - measured on the console: GoldHEN
	 * 2.4b18 returns -1 here, and the plugin's own sys_sdk_version() logs
	 * goldhen_sdk=0xffffffff for every title. The credential command is the one
	 * the app really needs, so it is the presence test; the version then just
	 * stays unknown. */
	if (gh_jailbreak(&jb)) {
		(void)gh_unjailbreak(&jb);
		return GH_VERSION_UNKNOWN;
	}
	return 0;
}

int gh_jailbreak(struct jailbreak_backup *jb)
{
	struct jailbreak_backup set;

	if (jb == NULL)
		return 0;
	memset(jb, 0, sizeof(*jb));
	if (gh_sys(500, 2 /* JAILBREAK */, (long)jb) != 0)
		return 0;

	/* Same trick as the plugin: keep the old block, set only paid and caps. */
	memset(&set, 0, sizeof(set));
	if (gh_sys(500, 2, (long)&set) != 0)
		set = *jb;
	set.cr_paid = 0x3800000000010003ULL;   /* SceShellCore */
	set.cr_caps[0] = ~0ULL;
	set.cr_caps[1] = ~0ULL;
	(void)gh_sys(500, 3 /* UNJAILBREAK */, (long)&set);
	return 1;
}

long gh_unjailbreak(struct jailbreak_backup *jb)
{
	if (jb == NULL)
		return -1;
	return gh_sys(500, 3, (long)jb);
}
