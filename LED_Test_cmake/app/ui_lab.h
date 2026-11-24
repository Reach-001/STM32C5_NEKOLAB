#ifndef APP_UI_LAB_H
#define APP_UI_LAB_H

#include "ui.h"

#include <array>
#include <cstdint>

namespace ui_lab {

enum class Page : uint8_t {
  root, display, colors, red, green, blue, white, black, gray, grid,
  input, widgets, basic, toggle, slider, dialog, result,
  toggles, checklist, options, radio, animated, progress, stepper, bars, count
};

/* 周期动画页与可变长度菜单区分开，渲染循环据此决定是否需要主动刷新 */
constexpr bool animated(Page page)
{
  return page == Page::progress || page == Page::bars;
}

/* 页面唯一标识，供渲染层区分「同一页内移动」与「换页」 */
constexpr const void *id(Page page)
{
  return reinterpret_cast<const void *>(static_cast<uintptr_t>(page) + 1U);
}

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

/* 新版测试组件用到的状态量 */
constexpr unsigned check_count = 4;   // 清单勾选项数
constexpr unsigned radio_count = 3;   // 单选按钮个数

struct State {
  Page page = Page::root;
  std::array<unsigned, static_cast<unsigned>(Page::count)> selection{};
  bool enabled = false;
  uint8_t level = 50;
  bool confirmed = false;
  uint32_t next = 0, previous = 0, pressed = 0;

  /* 清单勾选（Check list）与单选（Radio）各自保存下标，与当前页无关，跨页面可对照 */
  uint8_t checks = 0b0101;            // 第 0、2 项默认勾选
  uint8_t radio = 1;                  // 默认选中第 1 项
  uint8_t value = 52;                 // 选项行 / 步进器 / 进度条共用的数值

  unsigned cursor() const;
  bool input(ui_event_t event);
};

} // namespace ui_lab

#endif
