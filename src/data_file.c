#include "data_file.h"

#include <string.h>

static uint16_t read_little_endian_u16(const uint8_t *bytes)
{
	return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
}

static uint16_t read_big_endian_u16(const uint8_t *bytes)
{
	return (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

static uint32_t read_big_endian_u32(const uint8_t *bytes)
{
	return ((uint32_t)bytes[0] << 24) |
		((uint32_t)bytes[1] << 16) |
		((uint32_t)bytes[2] << 8) |
		(uint32_t)bytes[3];
}

DataSegmentKind data_segment_kind(uint8_t record_id)
{
	if (record_id == 0 || record_id == 176) {
		return DATA_SEGMENT_ARCHIVE_MARKER;
	}
	if (record_id == 1) {
		return DATA_SEGMENT_COPYRIGHT_TEXT;
	}
	if (record_id >= DATA_LEVEL_FIRST_RECORD &&
		record_id < DATA_LEVEL_FIRST_RECORD +
			DATA_LEVEL_BUNDLE_COUNT * DATA_LEVEL_RECORD_STRIDE) {
		switch ((record_id - DATA_LEVEL_FIRST_RECORD) %
				DATA_LEVEL_RECORD_STRIDE) {
		case 0:
			return DATA_SEGMENT_LEVEL_HEADER;
		case 1:
			return DATA_SEGMENT_LEVEL_MAP;
		default:
			return DATA_SEGMENT_LEVEL_AUXILIARY;
		}
	}
	if (record_id == 4) {
		return DATA_SEGMENT_RASTER_172X223;
	}
	if (record_id == 134) {
		return DATA_SEGMENT_RASTER_256X64;
	}
	if (record_id >= 135 && record_id <= 153) {
		return DATA_SEGMENT_MIDI_FILE;
	}
	if (record_id >= 154 && record_id <= 175) {
		return DATA_SEGMENT_INDEXED_IMAGE_320X200;
	}
	return DATA_SEGMENT_UNCLASSIFIED;
}

int data_record_index_entry_parse(const uint8_t *bytes, size_t length,
	DataRecordIndexEntry *entry)
{
	if (bytes == NULL || entry == NULL || length < 8) {
		return 0;
	}
	entry->offset = (uint32_t)bytes[0] |
		((uint32_t)bytes[1] << 8) |
		((uint32_t)bytes[2] << 16) |
		((uint32_t)bytes[3] << 24);
	entry->stored_size = read_little_endian_u16(bytes + 4);
	entry->checksum = read_little_endian_u16(bytes + 6);
	return 1;
}

int data_record_view_init(uint8_t record_id,
	const DataRecordIndexEntry *index, const uint8_t *stored_data,
	size_t stored_size, DataRecordView *record)
{
	if (record_id >= DATA_RECORD_COUNT || index == NULL || record == NULL ||
		stored_size != index->stored_size ||
		(stored_size != 0 && stored_data == NULL)) {
		return 0;
	}
	record->record_id = record_id;
	record->kind = data_segment_kind(record_id);
	record->index = *index;
	record->stored_data = stored_data;
	return 1;
}

int data_archive_marker_parse(const uint8_t *bytes, size_t length,
	DataArchiveMarker *marker)
{
	if (bytes == NULL || marker == NULL || length != sizeof(marker->bytes) ||
		memcmp(bytes, "CHARLIE II", sizeof(marker->bytes)) != 0) {
		return 0;
	}
	memcpy(marker->bytes, bytes, sizeof(marker->bytes));
	return 1;
}

int data_level_bundle_record_ids(unsigned int level_index,
	DataLevelBundleRecordIds *record_ids)
{
	unsigned int first_record;

	if (record_ids == NULL || level_index >= DATA_LEVEL_BUNDLE_COUNT) {
		return 0;
	}
	first_record = DATA_LEVEL_FIRST_RECORD +
		level_index * DATA_LEVEL_RECORD_STRIDE;
	record_ids->header_record_id = (uint8_t)first_record;
	record_ids->map_record_id = (uint8_t)(first_record + 1);
	record_ids->auxiliary_record_id = (uint8_t)(first_record + 2);
	return 1;
}

int data_level_header_parse(const uint8_t *bytes, size_t length,
	DataLevelHeader *header)
{
	DataLevelHeader parsed;

	if (bytes == NULL || header == NULL || length < 6) {
		return 0;
	}
	parsed.axis0_count = read_little_endian_u16(bytes);
	parsed.axis1_count = read_little_endian_u16(bytes + 2);
	parsed.auxiliary_decoded_size = read_little_endian_u16(bytes + 4);
	if (parsed.axis0_count == 0 || parsed.axis1_count == 0) {
		return 0;
	}
	*header = parsed;
	return 1;
}

int data_level_map_view(const DataLevelHeader *header,
	const uint8_t *decoded_bytes, size_t decoded_length,
	DataLevelMapView *map)
{
	size_t cell_count;
	size_t expected_length;

	if (header == NULL || decoded_bytes == NULL || map == NULL ||
		header->axis0_count == 0 || header->axis1_count == 0 ||
		(size_t)header->axis0_count >
			SIZE_MAX / (size_t)header->axis1_count) {
		return 0;
	}
	cell_count = (size_t)header->axis0_count * header->axis1_count;
	if (cell_count > SIZE_MAX / 2) {
		return 0;
	}
	expected_length = cell_count * 2;
	if (decoded_length != expected_length) {
		return 0;
	}
	map->axis0_count = header->axis0_count;
	map->axis1_count = header->axis1_count;
	map->cell_count = cell_count;
	map->cells_little_endian = decoded_bytes;
	return 1;
}

int data_level_map_get_cell(const DataLevelMapView *map,
	uint16_t axis0, uint16_t axis1, uint16_t *value)
{
	size_t index;

	if (map == NULL || value == NULL || map->cells_little_endian == NULL ||
		axis0 >= map->axis0_count || axis1 >= map->axis1_count) {
		return 0;
	}
	index = (size_t)axis1 * map->axis0_count + axis0;
	if (index >= map->cell_count) {
		return 0;
	}
	*value = read_little_endian_u16(map->cells_little_endian + index * 2);
	return 1;
}

int data_level_auxiliary_view(const DataLevelHeader *header,
	const uint8_t *decoded_bytes, size_t decoded_length,
	DataByteSpan *auxiliary)
{
	if (header == NULL || auxiliary == NULL ||
		(header->auxiliary_decoded_size != 0 && decoded_bytes == NULL) ||
		decoded_length != header->auxiliary_decoded_size) {
		return 0;
	}
	auxiliary->bytes = decoded_bytes;
	auxiliary->length = decoded_length;
	return 1;
}

int data_midi_file_view(const uint8_t *bytes, size_t length,
	DataMidiFileView *midi, DataMidiTrackView *tracks,
	size_t track_capacity)
{
	uint32_t header_length;
	uint16_t track_count;
	size_t cursor;
	size_t track_index;
	DataMidiFileView parsed;

	if (bytes == NULL || midi == NULL || length < 14 ||
		memcmp(bytes, "MThd", 4) != 0) {
		return 0;
	}
	header_length = read_big_endian_u32(bytes + 4);
	if (header_length < 6 || (uint64_t)header_length > length - 8) {
		return 0;
	}
	track_count = read_big_endian_u16(bytes + 10);
	if ((size_t)track_count > track_capacity ||
		(track_count != 0 && tracks == NULL)) {
		return 0;
	}
	cursor = 8 + (size_t)header_length;
	for (track_index = 0; track_index < track_count; track_index++) {
		uint32_t track_length;

		if (cursor > length || length - cursor < 8 ||
			memcmp(bytes + cursor, "MTrk", 4) != 0) {
			return 0;
		}
		track_length = read_big_endian_u32(bytes + cursor + 4);
		cursor += 8;
		if ((uint64_t)track_length > length - cursor) {
			return 0;
		}
		tracks[track_index].bytes = bytes + cursor;
		tracks[track_index].length = track_length;
		cursor += track_length;
	}
	if (cursor != length) {
		return 0;
	}
	parsed.format = read_big_endian_u16(bytes + 8);
	parsed.track_count = track_count;
	parsed.division = read_big_endian_u16(bytes + 12);
	parsed.bytes = bytes;
	parsed.length = length;
	parsed.tracks = tracks;
	*midi = parsed;
	return 1;
}

int data_indexed_image_view(const uint8_t *decoded_bytes,
	size_t decoded_length, DataIndexedImageView *image)
{
	if (decoded_bytes == NULL || image == NULL ||
		decoded_length != DATA_IMAGE_DECODED_SIZE) {
		return 0;
	}
	image->palette_rgb = decoded_bytes;
	image->pixels = decoded_bytes + DATA_IMAGE_PALETTE_SIZE;
	image->width = DATA_IMAGE_WIDTH;
	image->height = DATA_IMAGE_HEIGHT;
	return 1;
}

int data_indexed_raster_view(const uint8_t *decoded_bytes,
	size_t decoded_length, uint16_t width, uint16_t height,
	DataIndexedRasterView *raster)
{
	size_t pixel_count;

	if (decoded_bytes == NULL || raster == NULL || width == 0 || height == 0 ||
		(size_t)width > SIZE_MAX / (size_t)height) {
		return 0;
	}
	pixel_count = (size_t)width * height;
	if (decoded_length != pixel_count) {
		return 0;
	}
	raster->pixels = decoded_bytes;
	raster->width = width;
	raster->height = height;
	raster->pixel_count = pixel_count;
	return 1;
}
