#define FILEHANDLE_CACHE_DISABLE
#include "filesystem-z.c"
#include "filesystem-file-mem.c"

#include <string.h>
#include <unistd.h>

int ocpfilehandle_t_fill_default_ioctl (struct ocpfilehandle_t *s, const char *cmd, void *ptr) {return -1;}
const char *ocpfilehandle_t_fill_default_filename_override (struct ocpfilehandle_t *fh) { return 0; }
const char *ocpfile_t_fill_default_filename_override (struct ocpfile_t *file) { return 0; }
int adbMetaGet (const char *filename, const uint64_t filesize, const char *SIG, unsigned char **data, uint32_t *datasize) { return 1; /* not found */}
int adbMetaAdd (const char *filename, const uint64_t filesize, const char *SIG, const unsigned char *data, const uint32_t datasize) { return 0; }
void register_dirdecompressor(const struct ocpdirdecompressor_t *s) {}
struct ocpdir_t *ocpdir_t_fill_default_readdir_dir  (struct ocpdir_t *_self, uint32_t dirdb_ref) { return 0; }
struct ocpfile_t *ocpdir_t_fill_default_readdir_file (struct ocpdir_t *_self, uint32_t dirdb_ref) { return 0; }
uint32_t dirdbRef(uint32_t node, enum dirdb_use use) { return node; }
void dirdbUnref(uint32_t node, enum dirdb_use use) {}
void dirdbGetName_malloc(uint32_t node, char **name) { *name = strdup ("test"); }
void dirdbGetName_internalstr(uint32_t node, const char **name) { *name = "test"; }
uint32_t dirdbFindAndRef(uint32_t parent, const char *name, enum dirdb_use use) { return UINT32_MAX;}
void preemptive_framelock (void) {}

static void dummyfile_ref (struct ocpfile_t *d) {}
static void dummyfile_unref (struct ocpfile_t *d) {}

static void dummydir_ref (struct ocpdir_t *d) {}
static void dummydir_unref (struct ocpdir_t *d) {}
static ocpdirhandle_pt dummydir_readdir_start (struct ocpdir_t *d, void(*callback_file)(void *token, struct ocpfile_t *),
                                                                   void(*callback_dir )(void *token, struct ocpdir_t *), void *token) { return 0; }
static void dummydir_readdir_cancel (ocpdirhandle_pt h) {};
static int dummydir_readdir_iterate (ocpdirhandle_pt h) { return 0; }

int main(int argc, char *argv[])
{
	uint32_t size = 1024;
	char *mem = malloc (size);
	uint32_t fill = 0;

	while (1)
	{
		int res = read (0, mem + fill, size - fill);
		if (res <= 0)
		{
			break;
		}
		fill += res;
		if (fill == size)
		{
			if (size == UINT32_MAX) break;
			size = size * 2;
			mem = realloc (mem, size);
		}
	}

	fprintf (stderr, "Fetched %"PRIu32" bytes from stdin\n", fill);

	struct ocpdir_t dummydir;
	ocpdir_t_fill (
		&dummydir,
		dummydir_ref,
		dummydir_unref,
		0,
		dummydir_readdir_start,
		0,
		dummydir_readdir_cancel,
		dummydir_readdir_iterate,
		ocpdir_t_fill_default_readdir_dir,
		ocpdir_t_fill_default_readdir_file,
		0,
		0,
		0,
		0,
		0,
		0);
	struct ocpfile_t *file_origin = mem_file_open(&dummydir, 0, mem, fill);

	struct Z_ocpfile_t compressed_file = {0};
	compressed_file.head.ref = dummyfile_ref;
	compressed_file.head.unref = dummyfile_unref;
	compressed_file.compressedfile = file_origin;
	compressed_file.filesize_pending = 1;

	struct ocpfilehandle_t *h = Z_ocpfile_open (&compressed_file.head);//file_origin->open (file_origin);
	if (!h)
	{
		fprintf (stderr, "zfile_open failed\n");
		return 1;
	}
	char obuffer[65536];
	int64_t ofill;
	while ((ofill = h->read (h, obuffer, 65536)) > 0)
	{
		int offset = 0;
		while (offset < ofill)
		{
			int res = write (1, obuffer + offset, ofill - offset);
			if (res > 0)
			{
				offset += res;
			} else {
				fprintf (stderr, "write failed (%ld bytes)\n", ofill - offset);
				return 1;
			}
		}
	}
	if (ofill < 0)
	{
		fprintf(stderr, "read failed\n");
	}

	return 0;
}

