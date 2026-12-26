#pragma once

#include <stdint.h>

/*
 * GoldHEN syscall 500 - the same door the plugin opens for libSceAvSetting.
 * Layout of the credential block is copied from GoldHEN_Plugins_SDK/include/
 * GoldHEN.h so the plugin and the app cannot disagree about it.
 */
struct jailbreak_backup {
	uint32_t cr_uid;
	uint32_t cr_ruid;
	uint32_t cr_rgid;
	uint32_t cr_groups;
	uint64_t cr_paid;
	uint64_t cr_caps[2];
	void    *cr_prison;
	void    *fd_cdir;
	void    *fd_jdir;
	void    *fd_rdir;
};

/* GoldHEN is there but would not name its SDK version: GH_VERSION_UNKNOWN. */
#define GH_VERSION_UNKNOWN 0xFFFFFFFFu

uint32_t gh_version(void);                          /* 0 = syscall 500 silent  */
int      gh_jailbreak(struct jailbreak_backup *jb); /* 1 = full creds now      */
long     gh_unjailbreak(struct jailbreak_backup *jb);
