CC ?= gcc
CFLAGS ?= -O2 -fPIC -Wall -Wextra

BUILD_DIR ?= build
BLOBS_LIB_DIR ?= $(if $(wildcard blobs/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0),blobs/usr/lib64/maleoon910,/usr/lib64/maleoon910)
RUNTIME_MALEOON_DIR ?= /usr/lib64/maleoon910
RUNTIME_SHIM_DIR ?= /usr/lib64/maleoon910-gles

COMMON_LDFLAGS = -L$(BUILD_DIR) -L$(BLOBS_LIB_DIR) -Wl,--no-as-needed \
                 -lmaleoon_wl_shim -lGFX_hisi -ldl \
                 -Wl,-rpath,$(RUNTIME_SHIM_DIR):$(RUNTIME_MALEOON_DIR) \
                 -Wl,--allow-shlib-undefined

TARGETS = \
	$(BUILD_DIR)/libmaleoon_wl_shim.so \
	$(BUILD_DIR)/libgbm.so.1 \
	$(BUILD_DIR)/libEGL.so.1 \
	$(BUILD_DIR)/libGLESv2.so.2 \
	$(BUILD_DIR)/libwayland-egl.so.1 \
	$(BUILD_DIR)/libmaleoon_wl_bridge.so

all: check-blobs $(TARGETS)

check-blobs:
	@if [ ! -f "$(BLOBS_LIB_DIR)/libGFX_hisi.so.0.8.0" ]; then \
		echo "ERROR: libGFX_hisi.so.0.8.0 not found in $(BLOBS_LIB_DIR)" >&2; \
		echo "Please run: ./scripts/extract-blobs.sh --from <kylin_or_uos_rootfs>" >&2; \
		exit 1; \
	fi

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/libmaleoon_wl_shim.so: src/maleoon_wl_shim.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libmaleoon_wl_shim.so $< -lpthread -o $@

$(BUILD_DIR)/libgbm.so.1: src/maleoon_gbm_shim.c $(BUILD_DIR)/libmaleoon_wl_shim.so | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libgbm.so.1 $< $(COMMON_LDFLAGS) -o $@

$(BUILD_DIR)/libEGL.so.1: src/maleoon_egl_shim.c $(BUILD_DIR)/libmaleoon_wl_shim.so | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libEGL.so.1 $< $(COMMON_LDFLAGS) -o $@

$(BUILD_DIR)/libGLESv2.so.2: src/maleoon_gles2_shim.c $(BUILD_DIR)/libmaleoon_wl_shim.so | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libGLESv2.so.2 $< $(COMMON_LDFLAGS) -lpthread -o $@

$(BUILD_DIR)/libwayland-egl.so.1: src/maleoon_wayland_egl_shim.c $(BUILD_DIR)/libmaleoon_wl_shim.so | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libwayland-egl.so.1 $< $(COMMON_LDFLAGS) -o $@

$(BUILD_DIR)/libmaleoon_wl_bridge.so: src/maleoon_wl_bridge.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libmaleoon_wl_bridge.so $< -ldl -lpthread -o $@

clean:
	rm -rf $(BUILD_DIR)

distclean: clean
	rm -rf blobs dist

.PHONY: all check-blobs clean distclean
