# `bin/`

This folder contains the engine binaries and game data. For all intents and purposes, `bin/` can be any folder name.

## `bin/data`

This folder contains the necessary game data loaded by the engine. This *can* be modified as it's tied to `limen::io::root`.

### `bin/data/configs/`

The settings, one JSON per area (`engine`, `scenes`, `renderer`, `ext`, `physics`, `audio`, `window`), each rooted as the one tree (`limen::config`) they are merged into in name order. A Dreamcast disc's own (`bin/dreamcast/data/configs/`) replace the files of their names.

### `bin/data/audio/`

### `bin/data/cache/`

### `bin/data/entities/`

### `bin/data/fonts/`

### `bin/data/html/`

### `bin/data/log/`

### `bin/data/llm/`

### `bin/data/models/`

### `bin/data/scenes/`

### `bin/data/screenshots/`

### `bin/data/scripts/`

### `bin/data/shaders/`

### `bin/data/textures/`
