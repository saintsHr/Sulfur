#include "sulfur/shared/path.h"
#include "sulfur/shared/string.h"

const char *sf_path_name(const sf_path *path) {
    if (path->is_global || path->segment_count != 1) {
        return NULL;
    }

    return path->segments[0].name;
}

bool sf_path_add_segment(sf_arena *arena, sf_path *path, const char *name, sf_span span) {
    char *name_copy = sf_arena_copy_string(arena, name);

    if (name_copy == NULL) {
        return false;
    }

    sf_path_segment *segments = sf_arena_grow_one(
        arena, path->segments, path->segment_count, &path->segment_capacity,
        sizeof(sf_path_segment)
    );

    if (segments == NULL) {
        return false;
    }

    path->segments = segments;
    path->segments[path->segment_count++] =
        (sf_path_segment){.name = name_copy, .span = span};

    return true;
}
