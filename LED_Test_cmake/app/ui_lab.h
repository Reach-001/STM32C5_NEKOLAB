#ifndef APP_UI_LAB_H
#define APP_UI_LAB_H

#include "ui.h"

#include <array>
#include <cstdint>

namespace ui_lab {

enum class Page : uint8_t {
  root, display, colors, red, green, blue, white, black, gray, grid,
  input, widgets, basic, toggle, slider, dialog, result,
  toggles, checklist, options, radio, count
};

struct Entry {
  const char *label;
  Page page;
};

struct PageInfo {
  const char *title;
  Page parent;
  unsigned depth;
  const Entry *entries;
  unsigned count;
};

const PageInfo &info(Page page);

struct State {
  Page page = Page::root;
  std::array<unsigned, static_cast<unsigned>(Page::count)> selection{};
  bool enabled = false;
  uint8_t level = 50;
  bool confirmed = false;
  uint32_t next = 0, previous = 0, pressed = 0;
  uint8_t checks = 0b0101;
  uint8_t radio = 1;
  uint8_t value = 52;

  unsigned cursor() const;
  bool input(ui_event_t event);
};

} // namespace ui_lab

#endif
