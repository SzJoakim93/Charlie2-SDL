#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/data_file.h"

static void test_index_entry(void)
{
	const uint8_t bytes[8] = {
		0x39, 0x00, 0x00, 0x00, 0xdf, 0x1b, 0x7f, 0x89
	};
	DataRecordIndexEntry entry;

	assert(data_record_index_entry_parse(bytes, sizeof(bytes), &entry));
	assert(entry.offset == 0x39);
	assert(entry.stored_size == 7135);
	assert(entry.checksum == 0x897f);
	assert(!data_record_index_entry_parse(bytes, 7, &entry));
}

static void test_record_kinds_and_level_triplets(void)
{
	DataLevelBundleRecordIds ids;

	assert(data_segment_kind(0) == DATA_SEGMENT_ARCHIVE_MARKER);
	assert(data_segment_kind(1) == DATA_SEGMENT_COPYRIGHT_TEXT);
	assert(data_segment_kind(4) == DATA_SEGMENT_RASTER_172X223);
	assert(data_segment_kind(76) == DATA_SEGMENT_LEVEL_HEADER);
	assert(data_segment_kind(77) == DATA_SEGMENT_LEVEL_MAP);
	assert(data_segment_kind(78) == DATA_SEGMENT_LEVEL_AUXILIARY);
	assert(data_segment_kind(129) == DATA_SEGMENT_LEVEL_AUXILIARY);
	assert(data_segment_kind(134) == DATA_SEGMENT_RASTER_256X64);
	assert(data_segment_kind(135) == DATA_SEGMENT_MIDI_FILE);
	assert(data_segment_kind(153) == DATA_SEGMENT_MIDI_FILE);
	assert(data_segment_kind(154) == DATA_SEGMENT_INDEXED_IMAGE_320X200);
	assert(data_segment_kind(175) == DATA_SEGMENT_INDEXED_IMAGE_320X200);
	assert(data_segment_kind(176) == DATA_SEGMENT_ARCHIVE_MARKER);
	assert(data_segment_kind(75) == DATA_SEGMENT_UNCLASSIFIED);
	assert(data_segment_kind(130) == DATA_SEGMENT_UNCLASSIFIED);

	assert(data_level_bundle_record_ids(17, &ids));
	assert(ids.header_record_id == 127);
	assert(ids.map_record_id == 128);
	assert(ids.auxiliary_record_id == 129);
	assert(!data_level_bundle_record_ids(18, &ids));
}

static void test_record_and_marker_views(void)
{
	const uint8_t marker_bytes[10] = {
		'C', 'H', 'A', 'R', 'L', 'I', 'E', ' ', 'I', 'I'
	};
	DataArchiveMarker marker;
	DataRecordIndexEntry index = {0, 10, 0xf563};
	DataRecordView record;

	assert(data_archive_marker_parse(marker_bytes, sizeof(marker_bytes),
		&marker));
	assert(memcmp(marker.bytes, marker_bytes, sizeof(marker_bytes)) == 0);
	assert(!data_archive_marker_parse(marker_bytes, sizeof(marker_bytes) - 1,
		&marker));
	assert(data_record_view_init(0, &index, marker_bytes,
		sizeof(marker_bytes), &record));
	assert(record.kind == DATA_SEGMENT_ARCHIVE_MARKER);
	assert(record.index.stored_size == sizeof(marker_bytes));
	assert(!data_record_view_init(0, &index, marker_bytes,
		sizeof(marker_bytes) - 1, &record));
	assert(!data_record_view_init(DATA_RECORD_COUNT, &index, marker_bytes,
		sizeof(marker_bytes), &record));
}

static void test_decoder(void)
{
	const uint8_t input[] = {
		0x01, 'A',
		0x21,
		0x42, 0x55,
		0x62, 'B', 'C',
		0x82, 'D', 'E', 'F', 'G',
		0xa1,
		0xc1, 'H', 'I',
		0xc2, 'J', 'K', 'L'
	};
	const uint8_t expected[] = {
		'A', 0,
		0x55, 0x55,
		'B', 'C', 'B', 'C',
		'D', 'E', 'F', 'G', 'D', 'E', 'F', 'G',
		' ', 'H', 'I',
		'J', 'K', 'J', 'L'
	};
	uint8_t output[sizeof(expected)];
	uint8_t extended_input[] = {0x20, 0x2c, 0x01};
	uint8_t extended_output[300];
	size_t input_used;
	size_t index;

	assert(data_decode_bytes(input, sizeof(input), output, sizeof(output),
		&input_used));
	assert(input_used == sizeof(input));
	assert(memcmp(output, expected, sizeof(expected)) == 0);
	assert(data_decode_bytes(extended_input, sizeof(extended_input),
		extended_output, sizeof(extended_output), NULL));
	for (index = 0; index < sizeof(extended_output); index++) {
		assert(extended_output[index] == 0);
	}
	assert(!data_decode_bytes(input, 1, output, sizeof(output), NULL));
}

static void test_level_views(void)
{
	const uint8_t header_bytes[6] = {0xa0, 0x00, 0x70, 0x00, 0x60, 0x0d};
	DataLevelHeader header;
	DataLevelMapView map;
	DataByteSpan auxiliary;
	uint8_t *cells = (uint8_t *)calloc(160U * 112U, 2);
	uint8_t aux_bytes[3424];
	uint16_t value;

	assert(cells != NULL);
	assert(data_level_header_parse(header_bytes, sizeof(header_bytes), &header));
	assert(header.axis0_count == 160);
	assert(header.axis1_count == 112);
	assert(header.auxiliary_decoded_size == sizeof(aux_bytes));
	cells[(3U * 160U + 5U) * 2U] = 0x34;
	cells[(3U * 160U + 5U) * 2U + 1] = 0x12;
	assert(data_level_map_view(&header, cells, 160U * 112U * 2U, &map));
	assert(map.cell_count == 160U * 112U);
	assert(data_level_map_get_cell(&map, 5, 3, &value));
	assert(value == 0x1234);
	assert(!data_level_map_get_cell(&map, 160, 3, &value));
	assert(!data_level_map_view(&header, cells, 10, &map));
	assert(data_level_auxiliary_view(&header, aux_bytes, sizeof(aux_bytes),
		&auxiliary));
	assert(auxiliary.bytes == aux_bytes && auxiliary.length == sizeof(aux_bytes));
	assert(!data_level_auxiliary_view(&header, aux_bytes,
		sizeof(aux_bytes) - 1, &auxiliary));
	free(cells);
}

static void test_midi_view(void)
{
	const uint8_t bytes[] = {
		'M', 'T', 'h', 'd', 0x00, 0x00, 0x00, 0x06,
		0x00, 0x01, 0x00, 0x02, 0x00, 0x60,
		'M', 'T', 'r', 'k', 0x00, 0x00, 0x00, 0x02, 0x00, 0xff,
		'M', 'T', 'r', 'k', 0x00, 0x00, 0x00, 0x01, 0x7f
	};
	DataMidiTrackView tracks[2];
	DataMidiFileView midi;

	assert(data_midi_file_view(bytes, sizeof(bytes), &midi, tracks, 2));
	assert(midi.format == 1);
	assert(midi.track_count == 2);
	assert(midi.division == 0x60);
	assert(tracks[0].length == 2 && tracks[0].bytes[1] == 0xff);
	assert(tracks[1].length == 1 && tracks[1].bytes[0] == 0x7f);
	assert(!data_midi_file_view(bytes, sizeof(bytes), &midi, tracks, 1));
	assert(!data_midi_file_view(bytes, sizeof(bytes) - 1, &midi, tracks, 2));
}

static void test_image_views(void)
{
	uint8_t *image_bytes = (uint8_t *)calloc(DATA_IMAGE_DECODED_SIZE, 1);
	DataIndexedImageView image;
	DataIndexedRasterView raster;
	uint8_t raster_bytes[172U * 223U];

	assert(image_bytes != NULL);
	image_bytes[0] = 6;
	image_bytes[1] = 12;
	image_bytes[2] = 24;
	image_bytes[DATA_IMAGE_PALETTE_SIZE] = 9;
	assert(data_indexed_image_view(image_bytes, DATA_IMAGE_DECODED_SIZE,
		&image));
	assert(image.width == 320 && image.height == 200);
	assert(image.palette_rgb[0] == 6 && image.palette_rgb[2] == 24);
	assert(image.pixels[0] == 9);
	assert(!data_indexed_image_view(image_bytes,
		DATA_IMAGE_DECODED_SIZE - 1, &image));
	assert(data_indexed_raster_view(raster_bytes, sizeof(raster_bytes),
		172, 223, &raster));
	assert(raster.pixel_count == sizeof(raster_bytes));
	assert(!data_indexed_raster_view(raster_bytes,
		sizeof(raster_bytes) - 1, 172, 223, &raster));
	free(image_bytes);
}

int main(void)
{
	test_index_entry();
	test_record_kinds_and_level_triplets();
	test_record_and_marker_views();
	test_decoder();
	test_level_views();
	test_midi_view();
	test_image_views();
	puts("Data-file structure tests passed.");
	return 0;
}
