idf_component_register(
  SRCS "main.cpp"
  INCLUDE_DIRS "." "../../../common"
  REQUIRES espp__switch_pro espp__usb_device espp__hid-rp esp_tinyusb
)
