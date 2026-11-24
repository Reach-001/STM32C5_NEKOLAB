#include "ui_lab.h"

#include <algorithm>

namespace ui_lab {
namespace {

constexpr Entry categories[] = {
  {"Display", Page::display}, {"Input", Page::input}, {"Widgets", Page::widgets},
  {"Toggles", Page::toggles}, {"Animated", Page::animated},
};
constexpr Entry display_tests[] = {
  {"Solid colors", Page::colors}, {"Gray steps", Page::gray}, {"Pixel grid", Page::grid},
};
constexpr Entry colors[] = {
  {"Red", Page::red}, {"Green", Page::green}, {"Blue", Page::blue},
  {"White", Page::white}, {"Black", Page::black},
};
constexpr Entry widgets[] = {{"Basic controls", Page::basic}, {"Confirm dialog", Page::dialog}};
constexpr Entry basic[] = {{"Switch", Page::toggle}, {"Slider", Page::slider}};
constexpr Entry toggles[] = {{"Check list", Page::checklist}, {"Option row", Page::options}, {"Radio set", Page::radio}};
constexpr Entry animated[] = {{"Progress", Page::progress}, {"Stepper", Page::stepper}, {"Bars", Page::bars}};

template <unsigned N>
constexpr PageInfo menu(const char *title, Page parent, unsigned depth, const Entry (&entries)[N])
{
  return {title, parent, depth, entries, N};
}

constexpr PageInfo leaf(const char *title, Page parent, unsigned depth)
{
  return {title, parent, depth, nullptr, 0};
}

constexpr PageInfo pages[] = {
  menu("TEST LAB", Page::root, 1, categories),
  menu("DISPLAY TEST", Page::root, 2, display_tests),
  menu("SOLID COLORS", Page::display, 3, colors),
  leaf("RED", Page::colors, 4),
  leaf("GREEN", Page::colors, 4),
  leaf("BLUE", Page::colors, 4),
  leaf("WHITE", Page::colors, 4),
  leaf("BLACK", Page::colors, 4),
  leaf("GRAY STEPS", Page::display, 3),
  leaf("PIXEL GRID", Page::display, 3),
  leaf("INPUT EVENTS", Page::root, 2),
  menu("WIDGET TEST", Page::root, 2, widgets),
  menu("BASIC CONTROLS", Page::widgets, 3, basic),
  leaf("SWITCH TEST", Page::basic, 4),
  leaf("SLIDER TEST", Page::basic, 4),
  leaf("CONFIRM DIALOG", Page::widgets, 3),
  leaf("DIALOG RESULT", Page::dialog, 4),
  menu("TOGGLE TEST", Page::root, 2, toggles),
  leaf("CHECK LIST", Page::toggles, 3),
  leaf("OPTION ROW", Page::toggles, 3),
  leaf("RADIO SET", Page::toggles, 3),
  menu("ANIMATED", Page::root, 2, animated),
  leaf("PROGRESS", Page::animated, 3),
  leaf("STEPPER", Page::animated, 3),
  leaf("BARS", Page::animated, 3),
};
static_assert(sizeof(pages) / sizeof(pages[0]) == static_cast<unsigned>(Page::count));

void move(unsigned &cursor, unsigned count, ui_event_t event)
{
  if (event == UI_NEXT && cursor + 1U < count) ++cursor;
  if (event == UI_PREVIOUS && cursor != 0U) --cursor;
}

} // namespace

const PageInfo &info(Page page)
{
  return pages[static_cast<unsigned>(page)];
}

unsigned State::cursor() const
{
  return selection[static_cast<unsigned>(page)];
}

bool State::input(ui_event_t event)
{
  const auto &current = info(page);
  if (event == UI_BACK)
  {
    if (page == Page::root)
    {
      return false;
    }
    page = current.parent;
    return true;
  }

  auto &index = selection[static_cast<unsigned>(page)];
  if (current.count != 0U)
  {
    move(index, current.count, event);
    if (event == UI_ENTER)
    {
      page = current.entries[index].page;
      if (page == Page::input) next = previous = pressed = 0;
      if (page == Page::dialog) selection[static_cast<unsigned>(Page::dialog)] = 0;
    }
    return true;
  }

  switch (page)
  {
    case Page::input:
      if (event == UI_NEXT) ++next;
      else if (event == UI_PREVIOUS) ++previous;
      else if (event == UI_ENTER) ++pressed;
      break;
    case Page::toggle:
      if (event == UI_ENTER) enabled = !enabled;
      break;
    case Page::slider:
      if (event == UI_NEXT) level = std::min<unsigned>(100U, level + 5U);
      else if (event == UI_PREVIOUS) level = level >= 5U ? level - 5U : 0U;
      else if (event == UI_ENTER) level = 50U;
      break;
    case Page::dialog:
      move(index, 2U, event);
      if (event == UI_ENTER)
      {
        confirmed = index == 1U;
        page = Page::result;
      }
      break;
    case Page::checklist:
      // 旋转到清单项，短按切换勾选状态
      move(index, check_count, event);
      if (event == UI_ENTER) checks ^= static_cast<uint8_t>(1U << index);
      break;
    case Page::options:
      // 旋转修改数值并按 10% 档就近对齐，短按恢复默认值
      if (event == UI_NEXT) value = static_cast<uint8_t>(std::min<unsigned>(100U, value + 10U));
      else if (event == UI_PREVIOUS) value = static_cast<uint8_t>(value >= 10U ? value - 10U : 0U);
      else if (event == UI_ENTER) value = 50U;
      break;
    case Page::radio:
      // 单选组：旋转移动焦点，短按选中当前项
      move(index, radio_count, event);
      if (event == UI_ENTER) radio = static_cast<uint8_t>(index);
      break;
    case Page::progress:
      // 进度由动画循环推进；旋转直接设定数值，短按由容器切换暂停
      if (event == UI_NEXT) value = static_cast<uint8_t>(std::min<unsigned>(100U, value + 5U));
      else if (event == UI_PREVIOUS) value = static_cast<uint8_t>(value >= 5U ? value - 5U : 0U);
      break;
    case Page::stepper:
      // 以 5 为步长递增，到 100 后再按一次回到 0，保证数值不越界
      if (event == UI_ENTER)
        value = static_cast<uint8_t>(value >= 100U ? 0U : std::min<unsigned>(100U, value + 5U));
      break;
    case Page::bars:
      // 计时基准由渲染循环维护，短按由容器切换暂停
      break;
    default:
      break;
  }
  return true;
}

} // namespace ui_lab
