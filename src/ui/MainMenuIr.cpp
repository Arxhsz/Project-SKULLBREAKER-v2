#include "ui/MainMenu.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "StoragePaths.h"

namespace skull {
namespace {

constexpr uint16_t kBlack = RGB565_BLACK;
constexpr uint16_t kStatusLine = RGB565(30, 30, 30);
constexpr uint16_t kPanelSelected = RGB565(15, 15, 15);
constexpr uint16_t kBorder = RGB565(30, 30, 30);
constexpr uint16_t kBorderSelected = RGB565(226, 226, 226);
constexpr uint16_t kWhite = RGB565(238, 238, 238);
constexpr uint16_t kSoft = RGB565(122, 122, 122);
constexpr uint16_t kDim = RGB565(50, 50, 50);
constexpr uint16_t kLabel = RGB565(198, 198, 198);
constexpr uint16_t kSignalGreen = RGB565(36, 210, 86);
constexpr uint16_t kSignalYellow = RGB565(235, 186, 38);
constexpr uint16_t kSignalRed = RGB565(230, 55, 55);
constexpr uint16_t kWave = RGB565(78, 205, 255);

constexpr const char* kIrActionLabels[] = {
    "IR REMOTE", "IR ANALYZER", "SAVED REMOTES", "SIGNAL GENERATOR",
    "IR JAMMER"};
constexpr const char* kIrActionSubLabels[] = {
    "LEARN + REPLAY FLIPPER .IR",
    "WAVEFORM // RAW // DECODER",
    "BROWSE + TRANSMIT .IR FILES",
    "30-60 KHZ CARRIER // RX SEARCH",
    "RANDOM IR NOISE // ACTIVE TX"};
constexpr uint8_t kIrActionCount = 5;
constexpr uint8_t kIrRawRowsPerPage = 10;
constexpr uint8_t kIrRemoteVisibleRows = 7;
constexpr uint8_t kIrBrowserVisibleRows = 7;

constexpr const char* kSaveFormats[] = {"TXT REPORT", "FLIPPER .IR", "RAW DATA"};
constexpr const char* kFlipperIrHeader =
    "Filetype: IR signals file\nVersion: 1\n";
constexpr uint8_t kSaveFormatCount = 3;

constexpr const char* kKeyboardKeys[] = {
    "A","B","C","D","E","F","G",
    "H","I","J","K","L","M","N",
    "O","P","Q","R","S","T","U",
    "V","W","X","Y","Z","0","1",
    "2","3","4","5","6","7","8",
    "9","_","-","+","SPC","<","SAVE"};
constexpr uint8_t kKeyboardKeyCount =
    sizeof(kKeyboardKeys) / sizeof(kKeyboardKeys[0]);
constexpr uint8_t kKeyboardColumns = 7;

bool endsWithIgnoreCase(const char* value, const char* suffix) {
  if (value == nullptr || suffix == nullptr) return false;
  const size_t valueLength = std::strlen(value);
  const size_t suffixLength = std::strlen(suffix);
  if (suffixLength > valueLength) return false;
  const char* start = value + valueLength - suffixLength;
  for (size_t i = 0; i < suffixLength; ++i) {
    if (std::tolower(static_cast<unsigned char>(start[i])) !=
        std::tolower(static_cast<unsigned char>(suffix[i]))) return false;
  }
  return true;
}

bool isVisibleIrEntry(const FileManagerEntry& entry) {
  return entry.isDirectory || endsWithIgnoreCase(entry.name, ".ir");
}

uint8_t countVisibleIrEntries(const FileManagerSnapshot& snapshot) {
  uint8_t count = 0;
  for (uint8_t i = 0; i < snapshot.entryCount; ++i) {
    if (isVisibleIrEntry(snapshot.entries[i])) ++count;
  }
  return count;
}

int16_t rawIndexForVisible(const FileManagerSnapshot& snapshot,
                           uint8_t visibleIndex) {
  uint8_t seen = 0;
  for (uint8_t i = 0; i < snapshot.entryCount; ++i) {
    if (!isVisibleIrEntry(snapshot.entries[i])) continue;
    if (seen == visibleIndex) return i;
    ++seen;
  }
  return -1;
}

void parentPath(const char* path, char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0) return;
  std::snprintf(output, outputSize, "%s", path != nullptr ? path : "/");
  if (std::strcmp(output, "/") == 0) return;
  char* slash = std::strrchr(output, '/');
  if (slash == nullptr || slash == output) {
    std::snprintf(output, outputSize, "%s", "/");
  } else {
    *slash = '\0';
  }
}

void sanitizeFileStem(const char* source, char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0) return;
  size_t writeAt = 0;
  if (source != nullptr) {
    for (size_t i = 0; source[i] != '\0' && writeAt + 1U < outputSize; ++i) {
      const unsigned char c = static_cast<unsigned char>(source[i]);
      if (std::isalnum(c) || c == '_' || c == '-') {
        output[writeAt++] = static_cast<char>(c);
      } else if (std::isspace(c)) {
        output[writeAt++] = '_';
      }
    }
  }
  if (writeAt == 0) {
    const char* fallback = "REMOTE";
    while (*fallback != '\0' && writeAt + 1U < outputSize) {
      output[writeAt++] = *fallback++;
    }
  }
  output[writeAt] = '\0';
}

void appendKeyboardCharacter(char* buffer, size_t size, char value) {
  if (buffer == nullptr || size < 2) return;
  const size_t length = std::strlen(buffer);
  if (length + 1U >= size) return;
  buffer[length] = value;
  buffer[length + 1U] = '\0';
}

void deleteKeyboardCharacter(char* buffer) {
  if (buffer == nullptr) return;
  const size_t length = std::strlen(buffer);
  if (length > 0) buffer[length - 1U] = '\0';
}

void formatPathTail(const char* path, char* output, size_t outputSize,
                    size_t maxCharacters = 31) {
  if (output == nullptr || outputSize == 0) return;
  const char* safe = path != nullptr ? path : "";
  const size_t length = std::strlen(safe);
  if (length <= maxCharacters) {
    std::snprintf(output, outputSize, "%s", safe);
    return;
  }
  const size_t tail = maxCharacters > 3 ? maxCharacters - 3 : 0;
  std::snprintf(output, outputSize, "...%s", safe + length - tail);
}

const char* signalTypeLabel(const IrRemoteEntry& entry) {
  if (entry.parsed) return entry.protocol[0] != '\0' ? entry.protocol : "PARSED";
  return "RAW";
}

}  // namespace

void MainMenu::refreshIrSnapshot(IrCommand command) {
  if (irProvider_ == nullptr) {
    irSnapshot_ = IrSnapshot{};
    std::snprintf(irSnapshot_.status, sizeof(irSnapshot_.status), "%s",
                  "PROVIDER OFFLINE");
    return;
  }
  irProvider_(command, irSnapshot_);
}

void MainMenu::setIrSaveConfirmation(const char* text, bool success) {
  std::snprintf(irSaveConfirmation_, sizeof(irSaveConfirmation_), "%s",
                text != nullptr ? text : "");
  irSaveConfirmationOk_ = success;
}

void MainMenu::clearIrSaveConfirmation() {
  irSaveConfirmation_[0] = '\0';
  irSaveConfirmationOk_ = true;
}

void MainMenu::drawIrSaveFooter(int16_t y) {
  drawTechText(12, y, "HOLD: SAVE", kSignalGreen, 1, 1);
  if (irSaveConfirmation_[0] == '\0') return;
  const int16_t x = static_cast<int16_t>(
      228 - measureTechText(irSaveConfirmation_, 1, 1));
  drawTechText(std::max<int16_t>(82, x), y, irSaveConfirmation_,
               irSaveConfirmationOk_ ? kSignalGreen : kSignalRed, 1, 1);
}

void MainMenu::drawIrToolsRow(uint8_t index, bool selected) {
  if (index >= kIrActionCount) return;
  const int16_t y = static_cast<int16_t>(78 + index * 37);
  display_.fillRect(10, y, 220, 34, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, 34, 4,
                         selected ? kBorderSelected : kBorder);
  display_.fillRect(16, y + 5, 2, 24, selected ? kWhite : kDim);
  drawTechText(26, y + 5, kIrActionLabels[index],
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(26, y + 19, kIrActionSubLabels[index],
               selected ? kSoft : kDim, 1, 1);
  drawTechText(215, y + 9, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawIrToolsBody() {
  display_.fillRect(0, 42, 240, 278, kBlack);
  drawTechText(12, 47, "IR CONTROL LAB", kSoft, 1, 1);
  drawTechText(12, 61, "RX GPIO39 // TX GPIO2", kDim, 1, 1);
  display_.drawFastHLine(10, 73, 220, kStatusLine);
  for (uint8_t index = 0; index < kIrActionCount; ++index) {
    drawIrToolsRow(index, index == irSelected_);
  }
  display_.drawFastHLine(10, 268, 220, kStatusLine);
  drawTechText(12, 276, "LAST", kDim, 1, 1);
  drawTechText(48, 276,
               irSnapshot_.lastSignalValid ? irSnapshot_.protocolName : "NO CAPTURE",
               irSnapshot_.lastSignalValid ? kSignalGreen : kSoft, 1, 1);
  char count[40] = {0};
  std::snprintf(count, sizeof(count), "SIG %lu // TX %lu",
                static_cast<unsigned long>(irSnapshot_.signalCount),
                static_cast<unsigned long>(irSnapshot_.transmitCount));
  drawTechText(12, 298, count, kDim, 1, 1);
  drawTechText(228 - measureTechText("SELECT: OPEN", 1, 1), 298,
               "SELECT: OPEN", kSoft, 1, 1);
  presentRegion(0, 42, 240, 278);
}

void MainMenu::drawIrToolsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("IR SUITE");
  drawIrToolsBody();
  endAtomicRender();
}

void MainMenu::drawIrWaveform(int16_t x, int16_t y, int16_t width,
                              int16_t height) {
  display_.drawRoundRect(x, y, width, height, 3, kBorder);
  const int16_t left = x + 4;
  const int16_t right = x + width - 5;
  const int16_t highY = y + 10;
  const int16_t lowY = y + height - 11;
  display_.drawFastHLine(left, static_cast<int16_t>((highY + lowY) / 2),
                         right - left + 1, RGB565(18, 18, 18));

  if (!irSnapshot_.lastSignalValid || irSnapshot_.rawDurationCount == 0 ||
      irSnapshot_.lastSignalTotalUs == 0) {
    drawCenteredTechText(x + width / 2, y + height / 2 - 3,
                         "WAITING FOR IR", kSoft, 1, 1);
    return;
  }

  const uint16_t count = irSnapshot_.rawDurationCount;
  const uint16_t visibleCount = std::min<uint16_t>(
      count, static_cast<uint16_t>(std::max<uint16_t>(16U,
      static_cast<uint16_t>(count / std::max<uint8_t>(1, irGraphZoom_)))));
  uint32_t visibleUs = 0;
  for (uint16_t i = 0; i < visibleCount; ++i) visibleUs += irSnapshot_.rawDurationsUs[i];
  if (visibleUs == 0) return;

  int16_t cursorX = left;
  int16_t currentY = irSnapshot_.rawLevels[0] == 0 ? highY : lowY;
  for (uint16_t i = 0; i < visibleCount && cursorX <= right; ++i) {
    int16_t segmentWidth = static_cast<int16_t>(
        (static_cast<uint64_t>(irSnapshot_.rawDurationsUs[i]) *
         static_cast<uint32_t>(right - left + 1)) / visibleUs);
    if (segmentWidth < 1) segmentWidth = 1;
    int16_t nextX = std::min<int16_t>(right, cursorX + segmentWidth);
    display_.drawFastHLine(cursorX, currentY, nextX - cursorX + 1, kWave);
    if (i + 1U < visibleCount && nextX < right) {
      const int16_t nextY = irSnapshot_.rawLevels[i + 1U] == 0 ? highY : lowY;
      display_.drawFastVLine(nextX, std::min(currentY, nextY),
                             std::abs(nextY - currentY) + 1, kWave);
      currentY = nextY;
    }
    cursorX = nextX;
  }
}

void MainMenu::drawIrAnalyzerGraph() {
  drawCompactPageChrome("IR ANALYZER 1/3");
  drawTechText(12, 48, irSnapshot_.receiverRunning ? "LIVE CAPTURE" : "PAUSED",
               irSnapshot_.receiverRunning ? kSignalGreen : kSignalYellow, 1, 1);
  drawTechText(228 - measureTechText("SQUARE WAVE", 1, 1), 48,
               "SQUARE WAVE", kSoft, 1, 1);
  drawIrWaveform(10, 69, 220, 107);

  char line[64] = {0};
  std::snprintf(line, sizeof(line), "PULSES %u  MARK %u  SPACE %u",
                static_cast<unsigned>(irSnapshot_.rawDurationCount),
                static_cast<unsigned>(irSnapshot_.markCount),
                static_cast<unsigned>(irSnapshot_.spaceCount));
  drawTechText(12, 187, line, kWhite, 1, 1);
  std::snprintf(line, sizeof(line), "TOTAL %lu US  AVG %lu US",
                static_cast<unsigned long>(irSnapshot_.lastSignalTotalUs),
                static_cast<unsigned long>(irSnapshot_.averageDurationUs));
  drawTechText(12, 204, line, kSoft, 1, 1);
  std::snprintf(line, sizeof(line), "MIN %u  MAX %u  ZOOM X%u",
                static_cast<unsigned>(irSnapshot_.minimumDurationUs),
                static_cast<unsigned>(irSnapshot_.maximumDurationUs),
                static_cast<unsigned>(irGraphZoom_));
  drawTechText(12, 221, line, kSoft, 1, 1);
  std::snprintf(line, sizeof(line), "SIGNALS %lu  DROPPED %lu",
                static_cast<unsigned long>(irSnapshot_.signalCount),
                static_cast<unsigned long>(irSnapshot_.rejectedFrameCount));
  drawTechText(12, 238, line, kDim, 1, 1);

  display_.drawFastHLine(10, 267, 220, kStatusLine);
  drawTechText(12, 276, "UP/DN ZOOM  RIGHT PAGE", kSoft, 1, 1);
  drawTechText(12, 293, "SELECT PAUSE  LEFT CLEAR", kSoft, 1, 1);
  drawIrSaveFooter(309);
}

void MainMenu::drawIrAnalyzerRaw() {
  drawCompactPageChrome("IR ANALYZER 2/3");
  char summary[60] = {0};
  std::snprintf(summary, sizeof(summary), "%s // %u PULSES // %u BITS",
                irSnapshot_.lastSignalValid ? irSnapshot_.protocolName : "NO SIGNAL",
                static_cast<unsigned>(irSnapshot_.rawDurationCount),
                static_cast<unsigned>(irSnapshot_.bitCount));
  drawTechText(12, 48, summary,
               irSnapshot_.lastSignalValid ? kSignalGreen : kSoft, 1, 1);
  display_.drawFastHLine(10, 67, 220, kStatusLine);

  drawTechText(12, 76, irSnapshot_.bitTextHeuristic ? "BITS (HEURISTIC)" : "BITS",
               kDim, 1, 1);
  if (irSnapshot_.bitText[0] == '\0') {
    drawTechText(12, 92, "NO DECODED BITSTREAM", kSoft, 1, 1);
  } else {
    char bitsLine[34] = {0};
    const size_t bitLength = std::strlen(irSnapshot_.bitText);
    for (uint8_t row = 0; row < 4; ++row) {
      const size_t start = static_cast<size_t>(row) * 32U;
      if (start >= bitLength) break;
      const size_t copy = std::min<size_t>(32U, bitLength - start);
      std::memcpy(bitsLine, irSnapshot_.bitText + start, copy);
      bitsLine[copy] = '\0';
      drawTechText(12, static_cast<int16_t>(92 + row * 14), bitsLine,
                   kWhite, 1, 1);
    }
  }

  const uint8_t pageCount = irSnapshot_.rawDurationCount == 0 ? 1 :
      static_cast<uint8_t>((irSnapshot_.rawDurationCount + kIrRawRowsPerPage - 1U) /
                           kIrRawRowsPerPage);
  if (irRawPage_ >= pageCount) irRawPage_ = pageCount - 1U;
  const uint16_t start = static_cast<uint16_t>(irRawPage_ * kIrRawRowsPerPage);
  const uint16_t finish = std::min<uint16_t>(irSnapshot_.rawDurationCount,
                                             start + kIrRawRowsPerPage);
  display_.drawFastHLine(10, 151, 220, kStatusLine);
  for (uint16_t i = start; i < finish; ++i) {
    const uint8_t row = static_cast<uint8_t>(i - start);
    char rawLine[42] = {0};
    std::snprintf(rawLine, sizeof(rawLine), "%03u  %s  %6u US",
                  static_cast<unsigned>(i),
                  irSnapshot_.rawLevels[i] == 0 ? "MARK " : "SPACE",
                  static_cast<unsigned>(irSnapshot_.rawDurationsUs[i]));
    drawTechText(14, static_cast<int16_t>(160 + row * 13), rawLine,
                 irSnapshot_.rawLevels[i] == 0 ? kWhite : kSoft, 1, 1);
  }
  char page[22] = {0};
  std::snprintf(page, sizeof(page), "RAW PAGE %u/%u",
                static_cast<unsigned>(irRawPage_ + 1U),
                static_cast<unsigned>(pageCount));
  drawTechText(12, 276, page, kDim, 1, 1);
  drawTechText(12, 293, "UP/DN RAW PAGE  RIGHT DECODER", kSoft, 1, 1);
  drawIrSaveFooter(309);
}

void MainMenu::drawIrAnalyzerDecoder() {
  drawCompactPageChrome("IR ANALYZER 3/3");
  drawTechText(12, 49, "DECODED SIGNAL", kWhite, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);

  const char* protocol = irSnapshot_.lastSignalValid ? irSnapshot_.protocolName : "UNKNOWN";
  const char* flipper = irSnapshot_.flipperProtocol[0] != '\0'
      ? irSnapshot_.flipperProtocol : "RAW FALLBACK";
  drawInfoRow(80, "PROTOCOL", protocol);
  drawInfoRow(105, "FLIPPER TYPE", flipper);
  drawInfoRow(130, "VENDOR", irSnapshot_.vendorHint);

  char value[48] = {0};
  std::snprintf(value, sizeof(value), "0x%08lX",
                static_cast<unsigned long>(irSnapshot_.address32));
  drawInfoRow(155, "ADDRESS", value);
  std::snprintf(value, sizeof(value), "0x%08lX",
                static_cast<unsigned long>(irSnapshot_.command32));
  drawInfoRow(180, "COMMAND", value);
  std::snprintf(value, sizeof(value), "%u",
                static_cast<unsigned>(irSnapshot_.bitCount));
  drawInfoRow(205, "BITS", value);
  std::snprintf(value, sizeof(value), "0x%08lX%08lX",
                static_cast<unsigned long>(irSnapshot_.decodedRawData >> 32U),
                static_cast<unsigned long>(irSnapshot_.decodedRawData & 0xFFFFFFFFULL));
  drawInfoRow(230, "RAW VALUE", value);

  display_.drawFastHLine(10, 273, 220, kStatusLine);
  drawTechText(12, 282, "VENDOR DERIVED FROM PROTOCOL", kDim, 1, 1);
  drawTechText(12, 299, "RIGHT GRAPH  LEFT CLEAR", kSoft, 1, 1);
  drawIrSaveFooter(313);
}

void MainMenu::drawIrSaveFormatDialog() {
  drawCompactPageChrome("SAVE IR CAPTURE");
  drawTechText(12, 50, "CHOOSE EXPORT FORMAT", kSoft, 1, 1);
  display_.drawFastHLine(10, 69, 220, kStatusLine);
  for (uint8_t i = 0; i < kSaveFormatCount; ++i) {
    const int16_t y = static_cast<int16_t>(88 + i * 51);
    const bool selected = i == irSaveFormatSelected_;
    display_.fillRect(16, y, 208, 39, selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(16, y, 208, 39, 3,
                           selected ? kBorderSelected : kBorder);
    drawTechText(29, y + 14, kSaveFormats[i], selected ? kWhite : kLabel, 1, 1);
  }
  drawTechText(12, 261, "TXT = REPORT + MARK/SPACE", kDim, 1, 1);
  drawTechText(12, 278, "IR = FLIPPER COMPATIBLE", kDim, 1, 1);
  drawTechText(12, 295, "RAW = TIMINGS ONLY", kDim, 1, 1);
  drawTechText(12, 312, "SELECT SAVE // BOOT CANCEL", kSoft, 1, 1);
}

void MainMenu::drawIrNameKeyboard(const char* title, const char* value) {
  drawCompactPageChrome(title);
  display_.drawRoundRect(10, 48, 220, 33, 3, kBorderSelected);
  drawTechText(17, 60, value != nullptr && value[0] != '\0' ? value : "_",
               kWhite, 1, 1);

  for (uint8_t i = 0; i < kKeyboardKeyCount; ++i) {
    const uint8_t row = i / kKeyboardColumns;
    const uint8_t column = i % kKeyboardColumns;
    const int16_t x = static_cast<int16_t>(10 + column * 31);
    const int16_t y = static_cast<int16_t>(92 + row * 32);
    const bool selected = i == irKeyboardSelected_;
    display_.fillRect(x, y, 28, 27, selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(x, y, 28, 27, 2,
                           selected ? kBorderSelected : kBorder);
    const char* key = kKeyboardKeys[i];
    char shown[8] = {0};
    if (std::strlen(key) == 1U && std::isalpha(static_cast<unsigned char>(key[0])) &&
        irKeyboardLowercase_) {
      shown[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[0])));
      shown[1] = '\0';
      key = shown;
    }
    const int16_t textWidth = measureTechText(key, 1, 1);
    drawTechText(static_cast<int16_t>(x + (28 - textWidth) / 2), y + 10,
                 key, selected ? kWhite : kLabel, 1, 1);
  }
  drawTechText(12, 298, "HOLD SELECT: A/a", kDim, 1, 1);
  drawTechText(228 - measureTechText("BOOT: CANCEL", 1, 1), 298,
               "BOOT: CANCEL", kSoft, 1, 1);
}

void MainMenu::drawIrLearnWaiting() {
  drawCompactPageChrome("LEARN IR BUTTON");
  drawCenteredTechText(120, 70, "POINT ORIGINAL REMOTE", kWhite, 1, 1);
  drawCenteredTechText(120, 91, "AT THE IR RECEIVER", kSoft, 1, 1);
  display_.drawCircle(120, 154, 42, kBorderSelected);
  display_.drawCircle(120, 154, 30, kBorder);
  display_.fillCircle(120, 154, irSnapshot_.receiverInputHigh ? 4 : 8,
                      irSnapshot_.receiverInputHigh ? kSignalGreen : kSignalYellow);
  drawCenteredTechText(120, 215, "PRESS ONE BUTTON", kWhite, 1, 1);
  drawCenteredTechText(120, 237, irSnapshot_.status, kSoft, 1, 1);
  drawTechText(12, 295, "RX GPIO39 // ACTIVE LOW", kDim, 1, 1);
  drawTechText(12, 312, "BOOT: CANCEL LEARN", kSoft, 1, 1);
}

void MainMenu::drawIrLearnReview() {
  drawCompactPageChrome("SIGNAL LEARNED");
  drawTechText(12, 49, "CAPTURE COMPLETE", kSignalGreen, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);
  drawInfoRow(79, "PROTOCOL", irSnapshot_.protocolName);
  drawInfoRow(104, "VENDOR", irSnapshot_.vendorHint);
  drawInfoRow(129, "SAVE TYPE",
              irSnapshot_.parsedSaveRecommended ? "PARSED" : "RAW");
  char value[40] = {0};
  std::snprintf(value, sizeof(value), "0x%08lX",
                static_cast<unsigned long>(irSnapshot_.address32));
  drawInfoRow(154, "ADDRESS", value);
  std::snprintf(value, sizeof(value), "0x%08lX",
                static_cast<unsigned long>(irSnapshot_.command32));
  drawInfoRow(179, "COMMAND", value);
  std::snprintf(value, sizeof(value), "%u / %lu US",
                static_cast<unsigned>(irSnapshot_.rawDurationCount),
                static_cast<unsigned long>(irSnapshot_.lastSignalTotalUs));
  drawInfoRow(204, "PULSES", value);
  drawIrWaveform(12, 239, 216, 36);
  drawTechText(12, 287, "SELECT: NAME + SAVE BUTTON", kSignalGreen, 1, 1);
  drawTechText(12, 305, "LEFT: RETRY // BOOT: CANCEL", kSoft, 1, 1);
}

void MainMenu::drawIrSavedBrowser() {
  drawCompactPageChrome("SAVED REMOTES");
  char shownPath[40] = {0};
  formatPathTail(irBrowserPath_, shownPath, sizeof(shownPath), 32);
  drawTechText(12, 49, shownPath, kSoft, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);

  const uint8_t visibleCount = countVisibleIrEntries(fileManager_);
  if (!sdMounted_ || !fileManager_.sdMounted) {
    drawCenteredTechText(120, 132, "MICROSD NOT MOUNTED", kWhite, 1, 1);
    drawCenteredTechText(120, 154, "INSERT A CARD FOR SAVED REMOTES",
                         kSignalYellow, 1, 1);
    drawCenteredTechText(120, 176, "SELECT TO RETRY", kSoft, 1, 1);
  } else if (!fileManager_.operationOk) {
    drawCenteredTechText(120, 132, "SD READ INTERRUPTED", kWhite, 1, 1);
    drawCenteredTechText(120, 154, fileManager_.message, kSignalYellow, 1, 1);
    drawCenteredTechText(120, 176, "SELECT TO RETRY", kSoft, 1, 1);
  } else if (visibleCount == 0) {
    drawCenteredTechText(120, 141, "NO .IR FILES", kWhite, 1, 1);
    drawCenteredTechText(120, 163, "ADD FILES TO /TOOLS/IR/REMOTES", kSoft, 1, 1);
  }
  if (irBrowserSelected_ >= visibleCount && visibleCount > 0) {
    irBrowserSelected_ = visibleCount - 1U;
  }
  if (irBrowserSelected_ < irBrowserScroll_) irBrowserScroll_ = irBrowserSelected_;
  if (irBrowserSelected_ >= irBrowserScroll_ + kIrBrowserVisibleRows) {
    irBrowserScroll_ = irBrowserSelected_ - kIrBrowserVisibleRows + 1U;
  }

  for (uint8_t row = 0; row < kIrBrowserVisibleRows; ++row) {
    const uint8_t visibleIndex = static_cast<uint8_t>(irBrowserScroll_ + row);
    if (visibleIndex >= visibleCount) break;
    const int16_t rawIndex = rawIndexForVisible(fileManager_, visibleIndex);
    if (rawIndex < 0) continue;
    const FileManagerEntry& entry = fileManager_.entries[rawIndex];
    const bool selected = visibleIndex == irBrowserSelected_;
    const int16_t y = static_cast<int16_t>(76 + row * 27);
    display_.fillRect(10, y, 220, 24, selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(10, y, 220, 24, 2,
                           selected ? kBorderSelected : kBorder);
    drawTechText(17, y + 8, entry.isDirectory ? "[DIR]" : "[IR]",
                 entry.isDirectory ? kSignalYellow : kSignalGreen, 1, 1);
    char name[32] = {0};
    std::snprintf(name, sizeof(name), "%.27s", entry.name);
    drawTechText(56, y + 8, name, selected ? kWhite : kLabel, 1, 1);
  }
  drawTechText(12, 298, "SELECT OPEN // BOOT UP/BACK", kSoft, 1, 1);
  drawTechText(228 - measureTechText(fileManager_.message, 1, 1), 312,
               fileManager_.message, kDim, 1, 1);
}

void MainMenu::drawIrRemoteButtons() {
  drawCompactPageChrome("IR REMOTE");
  char title[38] = {0};
  std::snprintf(title, sizeof(title), "%.31s", irRemoteFileName_);
  drawTechText(12, 49, title, kWhite, 1, 1);
  char count[22] = {0};
  std::snprintf(count, sizeof(count), "%u BUTTONS",
                static_cast<unsigned>(irRemoteIndex_.entryCount));
  drawTechText(228 - measureTechText(count, 1, 1), 49, count, kSoft, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);

  if (irRemoteSelected_ >= irRemoteIndex_.entryCount && irRemoteIndex_.entryCount > 0) {
    irRemoteSelected_ = irRemoteIndex_.entryCount - 1U;
  }
  if (irRemoteSelected_ < irRemoteScroll_) irRemoteScroll_ = irRemoteSelected_;
  if (irRemoteSelected_ >= irRemoteScroll_ + kIrRemoteVisibleRows) {
    irRemoteScroll_ = irRemoteSelected_ - kIrRemoteVisibleRows + 1U;
  }

  for (uint8_t row = 0; row < kIrRemoteVisibleRows; ++row) {
    const uint8_t entryIndex = static_cast<uint8_t>(irRemoteScroll_ + row);
    if (entryIndex >= irRemoteIndex_.entryCount) break;
    const IrRemoteEntry& entry = irRemoteIndex_.entries[entryIndex];
    const bool selected = entryIndex == irRemoteSelected_;
    const int16_t y = static_cast<int16_t>(76 + row * 27);
    display_.fillRect(10, y, 220, 24, selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(10, y, 220, 24, 2,
                           selected ? kBorderSelected : kBorder);
    char name[24] = {0};
    std::snprintf(name, sizeof(name), "%.20s", entry.name);
    drawTechText(17, y + 8, name, selected ? kWhite : kLabel, 1, 1);
    const char* type = signalTypeLabel(entry);
    drawTechText(222 - measureTechText(type, 1, 1), y + 8, type,
                 entry.supported ? kSignalGreen : kSignalRed, 1, 1);
  }

  if (irSuiteMessage_[0] != '\0') {
    drawTechText(12, 270, irSuiteMessage_,
                 irSnapshot_.lastTransmitOk ? kSignalGreen : kSoft, 1, 1);
  }
  display_.drawFastHLine(10, 289, 220, kStatusLine);
  drawTechText(12, 297, "SELECT TX // RIGHT DETAILS", kSoft, 1, 1);
  drawTechText(12, 312,
               irRemoteLearning_ ? "HOLD SELECT: LEARN NEXT" : "BOOT: FILES",
               irRemoteLearning_ ? kSignalGreen : kDim, 1, 1);
}

void MainMenu::drawIrRemoteDetails() {
  drawCompactPageChrome("REMOTE DETAILS");
  if (irRemoteIndex_.entryCount == 0 ||
      irRemoteSelected_ >= irRemoteIndex_.entryCount) {
    drawCenteredTechText(120, 140, "NO BUTTON SELECTED", kSoft, 1, 1);
    return;
  }
  const IrRemoteEntry& entry = irRemoteIndex_.entries[irRemoteSelected_];
  drawTechText(12, 49, entry.name, kWhite, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);
  drawInfoRow(82, "TYPE", entry.parsed ? "PARSED" : "RAW");
  drawInfoRow(107, "PROTOCOL", signalTypeLabel(entry));
  char value[48] = {0};
  char vendor[32] = {0};
  describeIrVendor(entry.parsed ? entry.protocol : "RAW",
                   entry.address, entry.command, vendor, sizeof(vendor));
  drawInfoRow(132, "VENDOR", vendor);
  std::snprintf(value, sizeof(value), "0x%08lX",
                static_cast<unsigned long>(entry.address));
  drawInfoRow(157, "ADDRESS", entry.parsed ? value : "N/A");
  std::snprintf(value, sizeof(value), "0x%08lX",
                static_cast<unsigned long>(entry.command));
  drawInfoRow(182, "COMMAND", entry.parsed ? value : "N/A");
  std::snprintf(value, sizeof(value), "%lu HZ / %u PULSES",
                static_cast<unsigned long>(entry.frequencyHz),
                static_cast<unsigned>(entry.rawCount));
  drawInfoRow(207, "SIGNAL", entry.parsed ? "PROTOCOL ENCODED" : value);
  drawInfoRow(232, "TX SUPPORT", entry.supported ? "READY" : "UNSUPPORTED");
  display_.drawFastHLine(10, 274, 220, kStatusLine);
  drawTechText(12, 286, "SELECT: TRANSMIT", kSignalGreen, 1, 1);
  drawTechText(12, 306, "RIGHT/BOOT: BUTTON LIST", kSoft, 1, 1);
}

void MainMenu::drawIrSignalGenerator() {
  drawCompactPageChrome("IR SIGNAL GENERATOR");
  const bool running = irSnapshot_.generatorRunning;
  drawTechText(12, 48, running ? "TX CARRIER ACTIVE" : "TX CARRIER ARMED",
               running ? kSignalGreen : kSignalYellow, 1, 1);
  drawTechText(228 - measureTechText("GPIO2 ACTIVE-LOW", 1, 1), 48,
               "GPIO2 ACTIVE-LOW", kSoft, 1, 1);

  display_.drawRoundRect(10, 68, 220, 84, 5,
                         running ? kBorderSelected : kBorder);
  drawCenteredTechText(120, 79, "CARRIER FREQUENCY", kSoft, 1, 1);
  char frequency[20] = {0};
  std::snprintf(frequency, sizeof(frequency), "%lu",
                static_cast<unsigned long>(irSnapshot_.generatorFrequencyHz / 1000U));
  drawCenteredTechText(120, 101, frequency, kWhite, 3, 2);
  drawCenteredTechText(120, 136, "KHZ", kSoft, 1, 1);

  constexpr uint8_t barCount = 18;
  constexpr int16_t barWidth = 8;
  constexpr int16_t gap = 4;
  const int16_t startX = 13;
  const int16_t bottom = 230;
  const uint8_t phase = static_cast<uint8_t>((millis() / 90U) % 31U);
  for (uint8_t index = 0; index < barCount; ++index) {
    const uint8_t wave = static_cast<uint8_t>((phase + index * 5U) % 29U);
    const int16_t height = running
        ? static_cast<int16_t>(16 + ((wave * 9U + index * 7U) % 58U))
        : static_cast<int16_t>(7 + ((wave + index * 2U) % 20U));
    display_.fillRect(static_cast<int16_t>(startX + index * (barWidth + gap)),
                      static_cast<int16_t>(bottom - height), barWidth, height,
                      running ? kSignalGreen : kDim);
  }
  display_.drawFastHLine(10, 236, 220, kStatusLine);

  char burst[34] = {0};
  std::snprintf(burst, sizeof(burst), "BURSTS %lu // DUTY %u%%",
                static_cast<unsigned long>(irSnapshot_.generatorBurstCount),
                static_cast<unsigned>(irSnapshot_.generatorDutyPercent));
  drawTechText(12, 247, burst, kSoft, 1, 1);
  drawTechText(12, 267, "LEFT/RIGHT: 1 KHZ", kSoft, 1, 1);
  drawTechText(12, 286, running ? "SELECT: STOP TX" : "SELECT: START TX",
               running ? kSignalRed : kSignalGreen, 1, 1);
  drawTechText(228 - measureTechText("UP: SEARCHER", 1, 1), 286,
               "UP: SEARCHER", kSoft, 1, 1);
  drawTechText(12, 305, "BOOT: EXIT", kDim, 1, 1);
}

void MainMenu::drawIrSignalSearcher() {
  drawCompactPageChrome("IR SIGNAL SEARCHER");
  const bool scanning = irSnapshot_.receiverRunning;
  drawTechText(12, 48, scanning ? "RX SCANNING" : "RX PAUSED",
               scanning ? kSignalGreen : kSignalYellow, 1, 1);
  drawTechText(228 - measureTechText("GPIO39", 1, 1), 48,
               "GPIO39", kSoft, 1, 1);

  display_.drawRoundRect(10, 68, 220, 112, 5,
                         scanning ? kBorderSelected : kBorder);
  constexpr uint8_t barCount = 18;
  constexpr int16_t barWidth = 8;
  constexpr int16_t gap = 4;
  const int16_t startX = 13;
  const int16_t bottom = 166;
  const uint8_t phase = static_cast<uint8_t>((millis() / 100U) % 37U);
  const bool freshSignal = irSnapshot_.lastSignalValid &&
                           irSnapshot_.lastSignalAgeMs < 1400U;
  for (uint8_t index = 0; index < barCount; ++index) {
    const uint8_t wave = static_cast<uint8_t>((phase + index * 4U) % 31U);
    int16_t height = scanning
        ? static_cast<int16_t>(12 + ((wave * 5U + index * 9U) % 60U))
        : static_cast<int16_t>(6 + ((wave + index) % 18U));
    if (freshSignal) height = static_cast<int16_t>(26 + ((wave * 11U) % 52U));
    display_.fillRect(static_cast<int16_t>(startX + index * (barWidth + gap)),
                      static_cast<int16_t>(bottom - height), barWidth, height,
                      freshSignal ? kSignalGreen : (scanning ? kWave : kDim));
  }

  char result[48] = {0};
  if (!scanning) {
    std::snprintf(result, sizeof(result), "%s", "SELECT TO START SCANNING");
  } else if (freshSignal && irSnapshot_.detectedCarrierHz > 0) {
    std::snprintf(result, sizeof(result), "FOUND %lu KHZ // %s",
                  static_cast<unsigned long>(irSnapshot_.detectedCarrierHz / 1000U),
                  irSnapshot_.protocolName);
  } else if (freshSignal) {
    std::snprintf(result, sizeof(result), "%s", "RAW SIGNAL // CARRIER UNKNOWN");
  } else {
    std::snprintf(result, sizeof(result), "%s", "SCANNING // AIM REMOTE");
  }
  drawCenteredTechText(120, 192, result, freshSignal ? kSignalGreen : kWhite, 1, 1);

  drawInfoRow(216, "PROTOCOL", freshSignal ? irSnapshot_.protocolName : "---");
  char carrier[28] = {0};
  if (irSnapshot_.detectedCarrierHz > 0) {
    std::snprintf(carrier, sizeof(carrier), "%lu HZ",
                  static_cast<unsigned long>(irSnapshot_.detectedCarrierHz));
  } else {
    std::snprintf(carrier, sizeof(carrier), "%s", "UNKNOWN // SET MANUALLY");
  }
  drawInfoRow(241, "CARRIER", carrier);
  const bool carrierMapped = freshSignal && irSnapshot_.detectedCarrierHz > 0;
  drawInfoRow(266, "AUTO-SYNC",
              carrierMapped ? "APPLIED" : (freshSignal ? "NO PROTOCOL MAP" : "WAITING"));
  drawTechText(12, 296, scanning ? "SELECT: STOP RX" : "SELECT: START RX",
               scanning ? kSignalRed : kSignalGreen, 1, 1);
  drawTechText(228 - measureTechText("UP: GENERATOR", 1, 1), 296,
               "UP: GENERATOR", kSoft, 1, 1);
  drawTechText(12, 312, "BOOT: EXIT", kDim, 1, 1);
}

void MainMenu::drawIrNoiseGenerator() {
  drawCompactPageChrome("IR JAMMER");
  const bool running = irSnapshot_.noiseGeneratorRunning;
  drawTechText(12, 48, running ? "RANDOM NOISE ACTIVE" : "RANDOM NOISE ARMED",
               running ? kSignalGreen : kSignalYellow, 1, 1);
  drawTechText(228 - measureTechText("NOISE TX", 1, 1), 48,
               "NOISE TX", kSoft, 1, 1);

  display_.drawRoundRect(10, 68, 220, 80, 5,
                         running ? kBorderSelected : kBorder);
  drawCenteredTechText(120, 78, "CARRIER FREQUENCY", kSoft, 1, 1);
  char frequency[20] = {0};
  std::snprintf(frequency, sizeof(frequency), "%lu",
                static_cast<unsigned long>(irSnapshot_.noiseFrequencyHz / 1000U));
  drawCenteredTechText(120, 99, frequency, kWhite, 3, 2);
  drawCenteredTechText(120, 132, "KHZ", kSoft, 1, 1);

  constexpr uint8_t barCount = 18;
  constexpr int16_t barWidth = 8;
  constexpr int16_t gap = 4;
  const int16_t startX = 13;
  const int16_t bottom = 223;
  const uint8_t phase = static_cast<uint8_t>((millis() / 55U) % 41U);
  for (uint8_t index = 0; index < barCount; ++index) {
    const uint8_t noise = static_cast<uint8_t>(
        (phase * 13U + index * 17U + (irSnapshot_.noiseBurstCount & 0x1FU)) % 61U);
    const int16_t height = running
        ? static_cast<int16_t>(10 + noise)
        : static_cast<int16_t>(5 + (noise % 18U));
    display_.fillRect(static_cast<int16_t>(startX + index * (barWidth + gap)),
                      static_cast<int16_t>(bottom - height), barWidth, height,
                      running ? (irSnapshot_.noiseCarrierActive
                          ? kSignalGreen : kWave) : kDim);
  }
  display_.drawFastHLine(10, 230, 220, kStatusLine);

  char timing[48] = {0};
  std::snprintf(timing, sizeof(timing), "BURST %luUS // GAP %luUS",
                static_cast<unsigned long>(irSnapshot_.noiseBurstDurationUs),
                static_cast<unsigned long>(irSnapshot_.noiseGapDurationUs));
  drawTechText(12, 241, timing, kSoft, 1, 1);

  char activity[48] = {0};
  if (running) {
    const uint32_t elapsedSeconds = irSnapshot_.noiseElapsedMs / 1000U;
    const uint32_t elapsedMinutes = elapsedSeconds / 60U;
    std::snprintf(activity, sizeof(activity), "BURSTS %lu // RUN %02lu:%02lu",
                  static_cast<unsigned long>(irSnapshot_.noiseBurstCount),
                  static_cast<unsigned long>(elapsedMinutes),
                  static_cast<unsigned long>(elapsedSeconds % 60U));
  } else {
    std::snprintf(activity, sizeof(activity), "BURSTS %lu // DUTY %u%%",
                  static_cast<unsigned long>(irSnapshot_.noiseBurstCount),
                  static_cast<unsigned>(irSnapshot_.noiseDutyPercent));
  }
  drawTechText(12, 259, activity, running ? kSignalGreen : kSoft, 1, 1);

  drawTechText(12, 279, "LEFT/RIGHT: 1 KHZ", kSoft, 1, 1);
  drawTechText(12, 297, running ? "SELECT: STOP NOISE" : "SELECT: START NOISE",
               running ? kSignalRed : kSignalGreen, 1, 1);
  drawTechText(228 - measureTechText("CONTINUOUS", 1, 1), 297,
               "CONTINUOUS", kDim, 1, 1);
  drawTechText(12, 313, "BOOT: STOP + EXIT", kDim, 1, 1);
}

void MainMenu::drawIrRawView() {
  beginAtomicRender();
  display_.fillScreen(kBlack);
  switch (irViewMode_) {
    case IrViewMode::AnalyzerGraph: drawIrAnalyzerGraph(); break;
    case IrViewMode::AnalyzerRaw: drawIrAnalyzerRaw(); break;
    case IrViewMode::AnalyzerDecoder: drawIrAnalyzerDecoder(); break;
    case IrViewMode::SaveFormat: drawIrSaveFormatDialog(); break;
    case IrViewMode::RemoteNameKeyboard:
      drawIrNameKeyboard("NEW REMOTE NAME", irRemoteNameBuffer_); break;
    case IrViewMode::ButtonNameKeyboard:
      drawIrNameKeyboard("BUTTON NAME", irButtonNameBuffer_); break;
    case IrViewMode::LearnWaiting: drawIrLearnWaiting(); break;
    case IrViewMode::LearnReview: drawIrLearnReview(); break;
    case IrViewMode::SavedBrowser: drawIrSavedBrowser(); break;
    case IrViewMode::RemoteButtons: drawIrRemoteButtons(); break;
    case IrViewMode::RemoteDetails: drawIrRemoteDetails(); break;
    case IrViewMode::SignalGenerator: drawIrSignalGenerator(); break;
    case IrViewMode::SignalSearcher: drawIrSignalSearcher(); break;
    case IrViewMode::NoiseGenerator: drawIrNoiseGenerator(); break;
  }
  endAtomicRender();
}

void MainMenu::executeIrAction() {
  switch (irSelected_) {
    case 0: startIrLearnRemote(); return;
    case 1: startIrAnalyzer(); return;
    case 2: openIrSavedRemotes(); return;
    case 3: startIrSignalGeneratorApp(); return;
    case 4: startIrNoiseGeneratorApp(); return;
    default: return;
  }
}

void MainMenu::startIrSignalGeneratorApp() {
  startLaunchJob(LaunchJob::IrSignalGenerator, 0, "IR SIGNAL GENERATOR");
}

void MainMenu::startIrNoiseGeneratorApp() {
  startLaunchJob(LaunchJob::IrNoiseGenerator, 0, "IR JAMMER");
}

void MainMenu::startIrAnalyzer() {
  startLaunchJob(LaunchJob::IrAnalyzer, 0, "IR ANALYZER");
}

void MainMenu::beginIrKeyboard(bool remoteName) {
  irKeyboardForRemoteName_ = remoteName;
  irKeyboardSelected_ = 0;
  irKeyboardLowercase_ = false;
  irViewMode_ = remoteName ? IrViewMode::RemoteNameKeyboard
                           : IrViewMode::ButtonNameKeyboard;
}

void MainMenu::startIrLearnRemote() {
  irRemoteLearning_ = true;
  irRemoteIndex_ = IrRemoteIndex{};
  irRemoteSelected_ = 0;
  irRemoteScroll_ = 0;
  std::snprintf(irRemoteNameBuffer_, sizeof(irRemoteNameBuffer_), "REMOTE_%04lX",
                static_cast<unsigned long>(millis() & 0xFFFFUL));
  beginIrKeyboard(true);
  transitionTo(Screen::IrRawView, true);
}

void MainMenu::startIrLearnCapture() {
  refreshIrSnapshot(IrCommand::ClearCapture);
  refreshIrSnapshot(IrCommand::StartReceiver);
  irLearnBaselineSignalCount_ = irSnapshot_.signalCount;
  irViewMode_ = IrViewMode::LearnWaiting;
  std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", "WAITING FOR BUTTON");
  drawIrRawView();
}

void MainMenu::commitIrRemoteName() {
  if (fileManagerProvider_ == nullptr) {
    std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", "SD PROVIDER OFFLINE");
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  char stem[40] = {0};
  sanitizeFileStem(irRemoteNameBuffer_, stem, sizeof(stem));
  std::snprintf(irRemoteFileName_, sizeof(irRemoteFileName_), "%s.ir", stem);
  std::snprintf(irRemotePath_, sizeof(irRemotePath_), "%s/%s",
                storage_paths::kIrRemotes, irRemoteFileName_);
  const bool ok = fileManagerProvider_(FileManagerCommand::WriteTextFile,
                                       irRemotePath_, kFlipperIrHeader, fileManager_);
  if (!ok) {
    std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", fileManager_.message);
    playSoundEvent(SoundEvent::Error, errorChime_);
    drawIrRawView();
    return;
  }
  startIrLearnCapture();
}

void MainMenu::commitIrButtonName() {
  if (fileManagerProvider_ == nullptr || !irSnapshot_.lastSignalValid) return;
  String block;
  if (!buildFlipperSignalBlock(irSnapshot_, irButtonNameBuffer_, block)) {
    std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", "CAPTURE INVALID");
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  const bool ok = fileManagerProvider_(FileManagerCommand::AppendTextFile,
                                       irRemotePath_, block.c_str(), fileManager_);
  if (!ok) {
    std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", fileManager_.message);
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  refreshIrSnapshot(IrCommand::StopReceiver);
  if (!loadIrRemoteFile(irRemotePath_)) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  irRemoteSelected_ = irRemoteIndex_.entryCount > 0
      ? irRemoteIndex_.entryCount - 1U : 0;
  irRemoteScroll_ = irRemoteSelected_ >= kIrRemoteVisibleRows
      ? irRemoteSelected_ - kIrRemoteVisibleRows + 1U : 0;
  irViewMode_ = IrViewMode::RemoteButtons;
  std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", "BUTTON SAVED");
  playSoundEvent(SoundEvent::Selection, selectionChime_);
  drawIrRawView();
}

bool MainMenu::refreshIrBrowser(const char* path, bool preserveSelection) {
  if (fileManagerProvider_ == nullptr || path == nullptr) return false;
  char requestedPath[241] = {0};
  std::snprintf(requestedPath, sizeof(requestedPath), "%s", path);
  if (requestedPath[0] != '/') return false;
  const uint8_t previousSelection = irBrowserSelected_;
  const bool ok = fileManagerProvider_(FileManagerCommand::ListDirectory,
                                       requestedPath, nullptr, fileManager_);
  if (!ok) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    return false;
  }
  std::snprintf(irBrowserPath_, sizeof(irBrowserPath_), "%s", requestedPath);
  const uint8_t visibleCount = countVisibleIrEntries(fileManager_);
  irBrowserSelected_ = preserveSelection && visibleCount > 0
      ? std::min<uint8_t>(previousSelection, visibleCount - 1U) : 0;
  irBrowserScroll_ = 0;
  return true;
}

void MainMenu::openIrSavedRemotes() {
  startLaunchJob(LaunchJob::IrSavedRemotes, 0, "SAVED REMOTES");
}

bool MainMenu::loadIrRemoteFile(const char* path) {
  if (fileManagerProvider_ == nullptr || path == nullptr) return false;
  char requestedPath[241] = {0};
  std::snprintf(requestedPath, sizeof(requestedPath), "%s", path);
  if (requestedPath[0] != '/') return false;
  if (!fileManagerProvider_(FileManagerCommand::ReadTextFile,
                            requestedPath, nullptr, fileManager_)) return false;
  if (!fileManager_.textReadable || fileManager_.textTruncated) {
    std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s",
                  fileManager_.textTruncated ? "IR FILE TOO LARGE" : "IR FILE NOT TEXT");
    return false;
  }
  // FileManagerSnapshot already owns the full 12 KiB text buffer. Parsing it
  // directly avoids retaining a second 12,289-byte copy inside MainMenu.
  if (!parseIrRemoteIndex(fileManager_.text, irRemoteIndex_)) {
    std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", "INVALID FLIPPER IR FILE");
    return false;
  }
  std::snprintf(irRemotePath_, sizeof(irRemotePath_), "%s", requestedPath);
  const char* base = std::strrchr(requestedPath, '/');
  std::snprintf(irRemoteFileName_, sizeof(irRemoteFileName_), "%s",
                base != nullptr ? base + 1 : requestedPath);
  irRemoteSelected_ = 0;
  irRemoteScroll_ = 0;
  return true;
}

bool MainMenu::loadSelectedIrSignal() {
  if (!irRemoteIndex_.valid || irRemoteSelected_ >= irRemoteIndex_.entryCount) return false;
  return parseIrRemoteSignal(fileManager_.text, irRemoteIndex_,
                             irRemoteSelected_, irSelectedSignal_);
}

bool MainMenu::transmitSelectedIrSignal() {
  if (!loadSelectedIrSignal()) {
    std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", "SIGNAL UNSUPPORTED");
    playSoundEvent(SoundEvent::Error, errorChime_);
    return false;
  }
  const bool ok = transmitIrSignal(irSelectedSignal_, irSnapshot_);
  std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s",
                ok ? "TRANSMIT COMPLETE" : "TRANSMIT FAILED");
  playSoundEvent(ok ? SoundEvent::Selection : SoundEvent::Error,
                 ok ? selectionChime_ : errorChime_);
  drawIrRawView();
  return ok;
}

void MainMenu::saveIrCapture() {
  if (!irSnapshot_.lastSignalValid || fileManagerProvider_ == nullptr) {
    setIrSaveConfirmation("NO CAPTURE", false);
    playSoundEvent(SoundEvent::Error, errorChime_);
    irViewMode_ = static_cast<IrViewMode>(irAnalyzerPage_);
    drawIrRawView();
    return;
  }
  ++irCaptureSequence_;
  char stem[40] = {0};
  std::snprintf(stem, sizeof(stem), "IRCAP_%08lX_%02u",
                static_cast<unsigned long>(millis()),
                static_cast<unsigned>(irCaptureSequence_ % 100U));

  bool ok = false;
  if (irSaveFormatSelected_ == 0) {
    const String text = buildIrCaptureText(irSnapshot_);
    char path[241] = {0};
    std::snprintf(path, sizeof(path), "%s/%s.txt", storage_paths::kIrCaptures, stem);
    ok = fileManagerProvider_(FileManagerCommand::WriteTextFile,
                              path, text.c_str(), fileManager_);
  } else if (irSaveFormatSelected_ == 1) {
    String text = kFlipperIrHeader;
    String block;
    buildFlipperSignalBlock(irSnapshot_, "CAPTURE", block);
    text += block;
    char path[241] = {0};
    std::snprintf(path, sizeof(path), "%s/%s.ir", storage_paths::kIrCaptures, stem);
    ok = fileManagerProvider_(FileManagerCommand::WriteTextFile,
                              path, text.c_str(), fileManager_);
  } else {
    const String text = buildIrRawText(irSnapshot_);
    char path[241] = {0};
    std::snprintf(path, sizeof(path), "%s/%s.raw", storage_paths::kIrCaptures, stem);
    ok = fileManagerProvider_(FileManagerCommand::WriteTextFile,
                              path, text.c_str(), fileManager_);
  }
  std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s",
                ok ? "CAPTURE SAVED" : fileManager_.message);
  const char* savedLabel = irSaveFormatSelected_ == 0 ? "SAVED TXT" :
                           irSaveFormatSelected_ == 1 ? "SAVED .IR" :
                                                        "SAVED RAW";
  setIrSaveConfirmation(ok ? savedLabel : "SAVE FAILED", ok);
  playSoundEvent(ok ? SoundEvent::Selection : SoundEvent::Error,
                 ok ? selectionChime_ : errorChime_);
  irViewMode_ = static_cast<IrViewMode>(irAnalyzerPage_);
  drawIrRawView();
}

void MainMenu::resetIrCapture() {
  clearIrSaveConfirmation();
  refreshIrSnapshot(IrCommand::ClearCapture);
  irRawPage_ = 0;
  irGraphZoom_ = 1;
  drawIrRawView();
}

void MainMenu::activateIrKeyboardKey() {
  if (irKeyboardSelected_ >= kKeyboardKeyCount) return;
  const char* key = kKeyboardKeys[irKeyboardSelected_];
  char* target = irKeyboardForRemoteName_ ? irRemoteNameBuffer_ : irButtonNameBuffer_;
  const size_t targetSize = irKeyboardForRemoteName_
      ? sizeof(irRemoteNameBuffer_) : sizeof(irButtonNameBuffer_);

  if (std::strcmp(key, "<") == 0) {
    deleteKeyboardCharacter(target);
  } else if (std::strcmp(key, "SAVE") == 0) {
    if (target[0] == '\0') {
      playSoundEvent(SoundEvent::Error, errorChime_);
      return;
    }
    if (irKeyboardForRemoteName_) commitIrRemoteName();
    else commitIrButtonName();
    return;
  } else if (std::strcmp(key, "SPC") == 0) {
    appendKeyboardCharacter(target, targetSize, ' ');
  } else if (std::strlen(key) == 1U) {
    char value = key[0];
    if (std::isalpha(static_cast<unsigned char>(value)) && irKeyboardLowercase_) {
      value = static_cast<char>(std::tolower(static_cast<unsigned char>(value)));
    }
    appendKeyboardCharacter(target, targetSize, value);
  }
  drawIrRawView();
}

void MainMenu::handleIrMoveUp() {
  switch (irViewMode_) {
    case IrViewMode::SignalGenerator:
      refreshIrSnapshot(IrCommand::StopGenerator);
      refreshIrSnapshot(IrCommand::ClearCapture);
      refreshIrSnapshot(IrCommand::StartReceiver);
      irViewMode_ = IrViewMode::SignalSearcher;
      break;
    case IrViewMode::SignalSearcher:
      refreshIrSnapshot(IrCommand::StopReceiver);
      irViewMode_ = IrViewMode::SignalGenerator;
      break;
    case IrViewMode::NoiseGenerator:
      break;
    case IrViewMode::AnalyzerGraph:
      if (irGraphZoom_ < 8) ++irGraphZoom_;
      break;
    case IrViewMode::AnalyzerRaw:
      if (irRawPage_ > 0) --irRawPage_;
      break;
    case IrViewMode::SaveFormat:
      irSaveFormatSelected_ = irSaveFormatSelected_ == 0
          ? kSaveFormatCount - 1U : irSaveFormatSelected_ - 1U;
      break;
    case IrViewMode::RemoteNameKeyboard:
    case IrViewMode::ButtonNameKeyboard:
      irKeyboardSelected_ = irKeyboardSelected_ < kKeyboardColumns
          ? static_cast<uint8_t>(std::min<uint8_t>(
              kKeyboardKeyCount - 1U,
              irKeyboardSelected_ + kKeyboardColumns * 5U))
          : irKeyboardSelected_ - kKeyboardColumns;
      break;
    case IrViewMode::SavedBrowser: {
      const uint8_t count = countVisibleIrEntries(fileManager_);
      if (count > 0) irBrowserSelected_ = irBrowserSelected_ == 0 ? count - 1U : irBrowserSelected_ - 1U;
      break;
    }
    case IrViewMode::RemoteButtons:
    case IrViewMode::RemoteDetails:
      if (irRemoteIndex_.entryCount > 0) {
        irRemoteSelected_ = irRemoteSelected_ == 0
            ? irRemoteIndex_.entryCount - 1U : irRemoteSelected_ - 1U;
      }
      break;
    default: break;
  }
  drawIrRawView();
}

void MainMenu::handleIrMoveDown() {
  switch (irViewMode_) {
    case IrViewMode::SignalGenerator:
    case IrViewMode::SignalSearcher:
    case IrViewMode::NoiseGenerator:
      break;
    case IrViewMode::AnalyzerGraph:
      if (irGraphZoom_ > 1) --irGraphZoom_;
      break;
    case IrViewMode::AnalyzerRaw: {
      const uint8_t pageCount = irSnapshot_.rawDurationCount == 0 ? 1 :
          static_cast<uint8_t>((irSnapshot_.rawDurationCount + kIrRawRowsPerPage - 1U) /
                               kIrRawRowsPerPage);
      if (irRawPage_ + 1U < pageCount) ++irRawPage_;
      break;
    }
    case IrViewMode::SaveFormat:
      irSaveFormatSelected_ = static_cast<uint8_t>((irSaveFormatSelected_ + 1U) % kSaveFormatCount);
      break;
    case IrViewMode::RemoteNameKeyboard:
    case IrViewMode::ButtonNameKeyboard:
      irKeyboardSelected_ = static_cast<uint8_t>(
          (irKeyboardSelected_ + kKeyboardColumns) % kKeyboardKeyCount);
      break;
    case IrViewMode::SavedBrowser: {
      const uint8_t count = countVisibleIrEntries(fileManager_);
      if (count > 0) irBrowserSelected_ = static_cast<uint8_t>((irBrowserSelected_ + 1U) % count);
      break;
    }
    case IrViewMode::RemoteButtons:
    case IrViewMode::RemoteDetails:
      if (irRemoteIndex_.entryCount > 0) {
        irRemoteSelected_ = static_cast<uint8_t>((irRemoteSelected_ + 1U) % irRemoteIndex_.entryCount);
      }
      break;
    default: break;
  }
  drawIrRawView();
}

void MainMenu::handleIrMoveLeft() {
  switch (irViewMode_) {
    case IrViewMode::SignalGenerator:
      refreshIrSnapshot(IrCommand::GeneratorFrequencyDown);
      break;
    case IrViewMode::SignalSearcher:
      break;
    case IrViewMode::NoiseGenerator:
      refreshIrSnapshot(IrCommand::NoiseFrequencyDown);
      break;
    case IrViewMode::AnalyzerGraph:
    case IrViewMode::AnalyzerRaw:
    case IrViewMode::AnalyzerDecoder:
      resetIrCapture();
      return;
    case IrViewMode::RemoteNameKeyboard:
    case IrViewMode::ButtonNameKeyboard:
      irKeyboardSelected_ = irKeyboardSelected_ == 0
          ? kKeyboardKeyCount - 1U : irKeyboardSelected_ - 1U;
      break;
    case IrViewMode::LearnReview:
      startIrLearnCapture();
      return;
    case IrViewMode::SaveFormat:
      irViewMode_ = static_cast<IrViewMode>(irAnalyzerPage_);
      break;
    default: break;
  }
  drawIrRawView();
}

void MainMenu::handleIrMoveRight() {
  switch (irViewMode_) {
    case IrViewMode::SignalGenerator:
      refreshIrSnapshot(IrCommand::GeneratorFrequencyUp);
      break;
    case IrViewMode::SignalSearcher:
      break;
    case IrViewMode::NoiseGenerator:
      refreshIrSnapshot(IrCommand::NoiseFrequencyUp);
      break;
    case IrViewMode::AnalyzerGraph:
      irAnalyzerPage_ = 1;
      irViewMode_ = IrViewMode::AnalyzerRaw;
      irRawPage_ = 0;
      break;
    case IrViewMode::AnalyzerRaw:
      irAnalyzerPage_ = 2;
      irViewMode_ = IrViewMode::AnalyzerDecoder;
      break;
    case IrViewMode::AnalyzerDecoder:
      irAnalyzerPage_ = 0;
      irViewMode_ = IrViewMode::AnalyzerGraph;
      break;
    case IrViewMode::RemoteNameKeyboard:
    case IrViewMode::ButtonNameKeyboard:
      irKeyboardSelected_ = static_cast<uint8_t>((irKeyboardSelected_ + 1U) % kKeyboardKeyCount);
      break;
    case IrViewMode::RemoteButtons:
      irViewMode_ = IrViewMode::RemoteDetails;
      break;
    case IrViewMode::RemoteDetails:
      irViewMode_ = IrViewMode::RemoteButtons;
      break;
    default: break;
  }
  drawIrRawView();
}

void MainMenu::handleIrSelect() {
  switch (irViewMode_) {
    case IrViewMode::SignalGenerator: {
      const bool wasRunning = irSnapshot_.generatorRunning;
      refreshIrSnapshot(wasRunning
          ? IrCommand::StopGenerator : IrCommand::StartGenerator);
      if (wasRunning) restoreBacklightPwmAfterIr();
      break;
    }
    case IrViewMode::SignalSearcher:
      refreshIrSnapshot(irSnapshot_.receiverRunning
          ? IrCommand::StopReceiver : IrCommand::StartReceiver);
      break;
    case IrViewMode::NoiseGenerator: {
      const bool wasRunning = irSnapshot_.noiseGeneratorRunning;
      refreshIrSnapshot(wasRunning
          ? IrCommand::StopNoiseGenerator : IrCommand::StartNoiseGenerator);
      if (wasRunning) restoreBacklightPwmAfterIr();
      break;
    }
    case IrViewMode::AnalyzerGraph:
    case IrViewMode::AnalyzerRaw:
    case IrViewMode::AnalyzerDecoder:
      refreshIrSnapshot(irSnapshot_.receiverRunning
          ? IrCommand::StopReceiver : IrCommand::StartReceiver);
      break;
    case IrViewMode::SaveFormat:
      saveIrCapture();
      return;
    case IrViewMode::RemoteNameKeyboard:
    case IrViewMode::ButtonNameKeyboard:
      activateIrKeyboardKey();
      return;
    case IrViewMode::LearnReview:
      std::snprintf(irButtonNameBuffer_, sizeof(irButtonNameBuffer_), "BUTTON_%02u",
                    static_cast<unsigned>(irRemoteIndex_.entryCount + 1U));
      beginIrKeyboard(false);
      break;
    case IrViewMode::SavedBrowser: {
      const uint8_t visibleCount = countVisibleIrEntries(fileManager_);
      if (!fileManager_.operationOk || visibleCount == 0) {
        if (!refreshIrBrowser(irBrowserPath_, true)) {
          playSoundEvent(SoundEvent::Error, errorChime_);
        }
        drawIrRawView();
        return;
      }
      const int16_t rawIndex = rawIndexForVisible(fileManager_, irBrowserSelected_);
      if (rawIndex < 0) break;
      const FileManagerEntry& entry = fileManager_.entries[rawIndex];
      if (entry.isDirectory) {
        refreshIrBrowser(entry.path, false);
      } else if (loadIrRemoteFile(entry.path)) {
        irViewMode_ = IrViewMode::RemoteButtons;
      } else {
        playSoundEvent(SoundEvent::Error, errorChime_);
      }
      break;
    }
    case IrViewMode::RemoteButtons:
    case IrViewMode::RemoteDetails:
      transmitSelectedIrSignal();
      return;
    default: break;
  }
  drawIrRawView();
}

void MainMenu::handleIrLongSelect() {
  switch (irViewMode_) {
    case IrViewMode::SignalGenerator:
      refreshIrSnapshot(IrCommand::StopGenerator);
      refreshIrSnapshot(IrCommand::ClearCapture);
      refreshIrSnapshot(IrCommand::StartReceiver);
      irViewMode_ = IrViewMode::SignalSearcher;
      break;
    case IrViewMode::SignalSearcher:
      refreshIrSnapshot(IrCommand::StopReceiver);
      irViewMode_ = IrViewMode::SignalGenerator;
      break;
    case IrViewMode::NoiseGenerator:
      break;
    case IrViewMode::AnalyzerGraph: {
      if (!irSnapshot_.lastSignalValid || fileManagerProvider_ == nullptr) {
        setIrSaveConfirmation("NO CAPTURE", false);
        playSoundEvent(SoundEvent::Error, errorChime_);
        drawIrRawView();
        return;
      }
      ++irCaptureSequence_;
      char stem[40] = {0};
      std::snprintf(stem, sizeof(stem), "IRWAVE_%08lX_%02u",
                    static_cast<unsigned long>(millis()),
                    static_cast<unsigned>(irCaptureSequence_ % 100U));
      char vcdPath[241] = {0};
      char jsonPath[241] = {0};
      std::snprintf(vcdPath, sizeof(vcdPath), "%s/%s.vcd", storage_paths::kIrCaptures, stem);
      std::snprintf(jsonPath, sizeof(jsonPath), "%s/%s.json", storage_paths::kIrCaptures, stem);
      const String vcd = buildIrVcd(irSnapshot_);
      const String json = buildIrVcdMetadataJson(irSnapshot_);
      const bool vcdOk = fileManagerProvider_(FileManagerCommand::WriteTextFile,
                                              vcdPath, vcd.c_str(), fileManager_);
      const bool jsonOk = vcdOk && fileManagerProvider_(FileManagerCommand::WriteTextFile,
                                                        jsonPath, json.c_str(), fileManager_);
      const bool saved = vcdOk && jsonOk;
      std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s",
                    saved ? "VCD + JSON SAVED" : "WAVE EXPORT FAILED");
      setIrSaveConfirmation(saved ? "SAVED VCD+JSON" : "SAVE FAILED", saved);
      playSoundEvent(saved ? SoundEvent::Selection : SoundEvent::Error,
                     saved ? selectionChime_ : errorChime_);
      drawIrRawView();
      return;
    }
    case IrViewMode::AnalyzerRaw:
    case IrViewMode::AnalyzerDecoder:
      irSaveFormatSelected_ = 0;
      irViewMode_ = IrViewMode::SaveFormat;
      break;
    case IrViewMode::RemoteNameKeyboard:
    case IrViewMode::ButtonNameKeyboard:
      irKeyboardLowercase_ = !irKeyboardLowercase_;
      break;
    case IrViewMode::RemoteButtons:
      if (irRemoteLearning_) {
        startIrLearnCapture();
        return;
      }
      break;
    default: break;
  }
  drawIrRawView();
}

bool MainMenu::handleIrBack() {
  switch (irViewMode_) {
    case IrViewMode::SignalGenerator:
    case IrViewMode::SignalSearcher:
    case IrViewMode::NoiseGenerator:
      startLaunchJob(LaunchJob::IrClose, 0, "CLOSING IR GENERATOR");
      return true;
    case IrViewMode::AnalyzerGraph:
    case IrViewMode::AnalyzerRaw:
    case IrViewMode::AnalyzerDecoder:
      startLaunchJob(LaunchJob::IrClose, 0, "CLOSING IR ANALYZER");
      return true;
    case IrViewMode::SaveFormat:
      irViewMode_ = static_cast<IrViewMode>(irAnalyzerPage_);
      drawIrRawView();
      return true;
    case IrViewMode::RemoteNameKeyboard:
      irRemoteLearning_ = false;
      transitionTo(Screen::IrTools, false);
      return true;
    case IrViewMode::ButtonNameKeyboard:
      irViewMode_ = IrViewMode::LearnReview;
      drawIrRawView();
      return true;
    case IrViewMode::LearnWaiting:
    case IrViewMode::LearnReview:
      refreshIrSnapshot(IrCommand::Shutdown);
      if (irRemoteIndex_.valid) {
        irViewMode_ = IrViewMode::RemoteButtons;
        drawIrRawView();
      } else {
        transitionTo(Screen::IrTools, false);
      }
      return true;
    case IrViewMode::SavedBrowser:
      if (std::strcmp(irBrowserPath_, storage_paths::kIrRemotes) != 0) {
        char parent[241] = {0};
        parentPath(irBrowserPath_, parent, sizeof(parent));
        if (std::strlen(parent) < std::strlen(storage_paths::kIrRemotes)) {
          std::snprintf(parent, sizeof(parent), "%s", storage_paths::kIrRemotes);
        }
        refreshIrBrowser(parent, false);
        drawIrRawView();
      } else {
        startLaunchJob(LaunchJob::IrClose, 1, "CLOSING SAVED REMOTES");
      }
      return true;
    case IrViewMode::RemoteButtons:
      irViewMode_ = IrViewMode::SavedBrowser;
      refreshIrBrowser(irBrowserPath_, true);
      drawIrRawView();
      return true;
    case IrViewMode::RemoteDetails:
      irViewMode_ = IrViewMode::RemoteButtons;
      drawIrRawView();
      return true;
  }
  return false;
}

}  // namespace skull
