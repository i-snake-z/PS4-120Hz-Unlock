#pragma once

#include <stdint.h>

/*
 * GoldHEN's game patches, the half of a preset the plugin itself cannot do.
 *
 * Some titles only reach 120 Hz with a GoldHEN patch in front of them (the
 * games/README.md "needs GoldHEN's ... patch" rows): the patch goes in as
 * /data/GoldHEN/patches/xml/<TITLE_ID>.xml and GoldHEN reads one settings file
 * per patch, /data/GoldHEN/patches/settings/0x<hash>.txt, holding "1" or "0".
 * A preset's `patchname=` names the patch (or `;`-separated patches) the title
 * needs and the app offers to put it in place and switch it on - only after the
 * ini half of the preset is written, and only when the user says yes.
 *
 * What has to be right before a patch is switched on, and what this module
 * checks:
 *
 *   - the xml has to be the title's - its <TitleID> list must name the id the
 *     preset was fetched for, otherwise it may be another region's patch;
 *   - the <Metadata> entry has to be the one the preset named (Name, and the
 *     version: AppVer = the installed APP_VER, or "mask" - GoldHEN's own word
 *     for a patch that applies to every version of the title);
 *   - the settings file name is GoldHEN's: djb2 (64 bit) over
 *     Title + Name + AppVer + <xml path> + AppElf, as Itemzflow's patcher
 *     computes it and as the files already on the console confirm
 *     (tools/ghpatch.py --check verifies a repo's games/<TID>/<TID>.xml
 *     against it and against the console's settings folder).
 *
 * Nothing here brings its own credentials: the caller opens the GoldHEN window
 * (main.c, goldhen.h) around the calls that touch the filesystem.
 */

/* The two folders GoldHEN itself uses (config.h has them for the rest of the
 * app); one xml per title and one text file per patch. */
#define GH_PATCH_XML     "/data/GoldHEN/patches/xml/%s.xml"
#define GH_PATCH_SETTING "/data/GoldHEN/patches/settings/0x%016lx.txt"

/* The one buffer an xml is read or downloaded into. GoldHEN's biggest patch
 * files are a few hundred KB of <Line> entries; a file larger than this is
 * refused (GH_ERR_BIG) rather than cut short, because half a patch file that
 * parses is a patch file that lies about the patch. */
#define GH_XML_MAX       (512 * 1024)

#define GH_NAME_LEN      72
#define GH_VER_LEN       16
#define GH_TITLE_LEN     64
#define GH_ELF_LEN       32

typedef struct {
	char     title[GH_TITLE_LEN];   /* <Metadata Title=...>  - part of the hash */
	char     name[GH_NAME_LEN];     /* <Metadata Name=...>   - the GoldHEN menu label */
	char     ver[GH_VER_LEN];       /* <Metadata AppVer=...> - "01.29" or "mask" */
	char     appelf[GH_ELF_LEN];    /* <Metadata AppElf=...> */
	uint64_t hash;                  /* the settings file's number (gh_patch_hash) */
	int      on;                    /* the settings file says 1 */
} GhPatch;

/* Results of the two lookups. */
#define GH_OK          0
#define GH_ERR_NOXML  -1      /* /data/GoldHEN/patches/xml/<tid>.xml is not there */
#define GH_ERR_NOMATCH -2     /* the xml is there, no patch by that name/version */
#define GH_ERR_TID     -3     /* the xml is not for this title id               */
#define GH_ERR_BIG    -4      /* the xml is bigger than GH_XML_MAX              */
#define GH_ERR_IO     -5      /* could not be written                           */

/* The shared xml buffer (GH_XML_MAX bytes), NUL-terminated after every read:
 * gh_patch_installed() fills it with the console's copy, remote_patch_fetch()
 * with the repo's (remote.h). */
char *gh_xml_buf(void);

/* GoldHEN's settings-file number: djb2 over the five strings, in this order. */
uint64_t gh_patch_hash(const char *title, const char *name, const char *ver,
                       const char *tid, const char *appelf);

/* 1 = the settings file for `hash` is there and holds 1, 0 = off or absent. */
int gh_patch_is_on(uint64_t hash);

/* Look for `name` at version `ver` ("" = any) in the xml text in memory and
 * fill `out`. 0 = found. Also checks that the file is `tid`'s. */
int gh_patch_scan(const char *xml, const char *tid, const char *name, const char *ver,
                  GhPatch *out);

/* The same, out of /data/GoldHEN/patches/xml/<tid>.xml. GH_ERR_NOXML when the
 * title has no xml at all (GoldHEN never downloaded one, or the app has never
 * been here). */
int gh_patch_installed(const char *tid, const char *name, const char *ver, GhPatch *out);

/* Switch the patch on: write "1\n" to its settings file, creating the settings
 * folder if GoldHEN has never written one. 0 = written. */
int gh_patch_activate(const GhPatch *p);

/* Put `len` bytes of xml in place as /data/GoldHEN/patches/xml/<tid>.xml. A
 * file already there is kept as <tid>.xml.bak first (GoldHEN ignores it - only
 * *.xml is read), so a console whose own copy held more patches can be put
 * back by hand. 0 = written, GH_ERR_IO = not written (the old file is back in
 * place). The bytes are not compared with what is there: the caller only gets
 * here when the console's copy could not deliver the patch. */
int gh_patch_save_xml(const char *tid, const char *data, int len);
