#ifndef CHARLIE2_DATA_FILE_H
#define CHARLIE2_DATA_FILE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define DATA_RECORD_COUNT 177U
#define DATA_INDEX_ENTRY_SIZE 8U
#define DATA_LEVEL_BUNDLE_COUNT 18U
#define DATA_LEVEL_FIRST_RECORD 76U
#define DATA_LEVEL_RECORD_STRIDE 3U
#define DATA_IMAGE_WIDTH 320U
#define DATA_IMAGE_HEIGHT 200U
#define DATA_IMAGE_PALETTE_SIZE (256U * 3U)
#define DATA_IMAGE_PIXEL_SIZE (DATA_IMAGE_WIDTH * DATA_IMAGE_HEIGHT)
#define DATA_IMAGE_DECODED_SIZE \
	(DATA_IMAGE_PALETTE_SIZE + DATA_IMAGE_PIXEL_SIZE)

typedef struct {
	uint32_t offset;
	uint16_t stored_size;
	uint16_t checksum;
} DataRecordIndexEntry;

typedef struct {
	FILE *file;
	long file_size;
	DataRecordIndexEntry entries[DATA_RECORD_COUNT];
} DataArchive;

typedef enum {
	DATA_SEGMENT_UNCLASSIFIED,
	DATA_SEGMENT_ARCHIVE_MARKER,
	DATA_SEGMENT_COPYRIGHT_TEXT,
	DATA_SEGMENT_LEVEL_HEADER,
	DATA_SEGMENT_LEVEL_MAP,
	DATA_SEGMENT_LEVEL_AUXILIARY,
	DATA_SEGMENT_RASTER_172X223,
	DATA_SEGMENT_RASTER_256X64,
	DATA_SEGMENT_MIDI_FILE,
	DATA_SEGMENT_INDEXED_IMAGE_320X200
} DataSegmentKind;

typedef struct {
	uint8_t record_id;
	DataSegmentKind kind;
	DataRecordIndexEntry index;
	const uint8_t *stored_data;
} DataRecordView;

typedef struct {
	uint8_t bytes[10];
} DataArchiveMarker;

typedef struct {
	const uint8_t *bytes;
	size_t length;
} DataByteSpan;

typedef struct {
	uint16_t axis0_count;
	uint16_t axis1_count;
	uint16_t auxiliary_decoded_size;
} DataLevelHeader;

typedef struct {
	uint16_t axis0_count;
	uint16_t axis1_count;
	size_t cell_count;
	const uint8_t *cells_little_endian;
} DataLevelMapView;

typedef struct {
	DataLevelHeader header;
	DataLevelMapView map;
	DataByteSpan auxiliary;
} DataLevelView;

typedef struct {
	DataLevelHeader header;
	uint8_t *map_bytes;
	size_t map_size;
	uint8_t *auxiliary_bytes;
	size_t auxiliary_size;
} DataLevelData;

typedef struct {
	uint8_t header_record_id;
	uint8_t map_record_id;
	uint8_t auxiliary_record_id;
} DataLevelBundleRecordIds;

typedef struct {
	const uint8_t *bytes;
	size_t length;
} DataMidiTrackView;

typedef struct {
	uint16_t format;
	uint16_t track_count;
	uint16_t division;
	const uint8_t *bytes;
	size_t length;
	DataMidiTrackView *tracks;
} DataMidiFileView;

typedef struct {
	const uint8_t *palette_rgb;
	const uint8_t *pixels;
	uint16_t width;
	uint16_t height;
} DataIndexedImageView;

typedef struct {
	const uint8_t *pixels;
	uint16_t width;
	uint16_t height;
	size_t pixel_count;
} DataIndexedRasterView;

DataSegmentKind data_segment_kind(uint8_t record_id);
int data_record_index_entry_parse(const uint8_t *bytes, size_t length,
	DataRecordIndexEntry *entry);
int data_archive_open(DataArchive *archive, const char *path,
	const DataRecordIndexEntry *entries, size_t entry_count);
void data_archive_close(DataArchive *archive);
int data_archive_read_record(DataArchive *archive, uint8_t record_id,
	uint8_t **stored_data, size_t *stored_size);
int data_decode_bytes(const uint8_t *input, size_t input_size,
	uint8_t *output, size_t output_size, size_t *input_used);
int data_level_load(DataArchive *archive, unsigned int level_index,
	DataLevelData *level);
void data_level_free(DataLevelData *level);
int data_record_view_init(uint8_t record_id,
	const DataRecordIndexEntry *index, const uint8_t *stored_data,
	size_t stored_size, DataRecordView *record);
int data_archive_marker_parse(const uint8_t *bytes, size_t length,
	DataArchiveMarker *marker);
int data_level_bundle_record_ids(unsigned int level_index,
	DataLevelBundleRecordIds *record_ids);
int data_level_header_parse(const uint8_t *bytes, size_t length,
	DataLevelHeader *header);
int data_level_map_view(const DataLevelHeader *header,
	const uint8_t *decoded_bytes, size_t decoded_length,
	DataLevelMapView *map);
int data_level_map_get_cell(const DataLevelMapView *map,
	uint16_t axis0, uint16_t axis1, uint16_t *value);
int data_level_auxiliary_view(const DataLevelHeader *header,
	const uint8_t *decoded_bytes, size_t decoded_length,
	DataByteSpan *auxiliary);
int data_midi_file_view(const uint8_t *bytes, size_t length,
	DataMidiFileView *midi, DataMidiTrackView *tracks,
	size_t track_capacity);
int data_indexed_image_view(const uint8_t *decoded_bytes,
	size_t decoded_length, DataIndexedImageView *image);
int data_indexed_raster_view(const uint8_t *decoded_bytes,
	size_t decoded_length, uint16_t width, uint16_t height,
	DataIndexedRasterView *raster);

#endif
