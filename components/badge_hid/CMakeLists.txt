idf_component_register(
	SRCS
		"src/badge_hid_host.c"
		"src/badge_hid_drivers.c"
	INCLUDE_DIRS
		"include"
	REQUIRES
		usb
		badge-bsp
		usb_host_hid
		hid-host
	PRIV_REQUIRES
		esp_timer
)

# tpk_badge_hid of tanmatsu-port-kit 0.4.2, without its Kconfig. The game reads
# the mouse and the gamepad from badge_hid_take_state(), not from the BSP's
# navigation events (see src/badge_hid_host.c).
target_compile_definitions(${COMPONENT_LIB} PRIVATE BADGE_HID_NO_NAVIGATION)
