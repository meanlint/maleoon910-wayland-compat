CC ?= gcc
CFLAGS ?= -O2 -fPIC -Wall -Wextra

BUILD_DIR ?= build
RUNTIME_MALEOON_DIR ?= /usr/lib64/maleoon910
RUNTIME_SHIM_DIR ?= /usr/lib64/maleoon910-gles

PLUGIN_LDFLAGS = -ldl -lpthread -Wl,-z,nodelete \
                 -Wl,-rpath,'$(RUNTIME_MALEOON_DIR):$(RUNTIME_SHIM_DIR):$$ORIGIN:$$ORIGIN/..'

TARGETS = \
	$(BUILD_DIR)/libmaleoon_wl_shim.so \
	$(BUILD_DIR)/libmaleoon_wl_bridge.so \
	$(BUILD_DIR)/libEGL_maleoon910.so.0 \
	$(BUILD_DIR)/hisi-dpu_gbm.so

all: $(TARGETS)

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/libmaleoon_wl_shim.so: src/maleoon_wl_shim.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libmaleoon_wl_shim.so -Wl,-z,nodelete $< -lpthread -o $@

$(BUILD_DIR)/libmaleoon_wl_bridge.so: src/maleoon_wl_bridge.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libmaleoon_wl_bridge.so $< -ldl -lpthread -o $@

$(BUILD_DIR)/libEGL_maleoon910.so.0: src/maleoon_glvnd_egl.c src/maleoon_gbm_abi.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -Isrc -shared -Wl,-soname,libEGL_maleoon910.so.0 $< $(PLUGIN_LDFLAGS) -o $@

$(BUILD_DIR)/hisi-dpu_gbm.so: src/maleoon_gbm_backend.c src/maleoon_gbm_abi.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -Isrc -shared -Wl,-soname,hisi-dpu_gbm.so $< $(PLUGIN_LDFLAGS) -o $@

clean:
	rm -rf $(BUILD_DIR)

distclean: clean
	rm -rf blobs dist

.PHONY: all clean distclean
