#pragma once

#include <stddef.h>

#define MUX_EXTRACT_OK      0
#define MUX_EXTRACT_ERR     1
#define MUX_EXTRACT_BLOCKED 2
#define MUX_EXTRACT_MISSING 3
#define MUX_EXTRACT_RDONLY  4
#define MUX_EXTRACT_FULL    5

void extraction_poll(void);

int extraction_last_result(void);

int extract_zip_to_dir_with_progress(const char *filename, const char *output, void (*callback)(char *result));

int extract_zip_to_dir(const char *filename, const char *output);

int extract_file_from_zip(const char *zip_path, const char *file_name, const char *output_path);

int read_file_from_zip(const char *zip_path, const char *file_name, char *out, size_t out_size);
