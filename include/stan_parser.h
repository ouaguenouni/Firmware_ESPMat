#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

// Parseur C++ portable : utilise par le firmware ET par les tests sur ordinateur.
// Le HTML est recu en flux ; seul le bloc <li> courant est conserve (4 ko max).
namespace stan {

constexpr size_t MAX_ROWS = 8;
constexpr size_t MAX_PASSAGES = 3;
constexpr size_t MAX_BODY = 32768;
enum class Source { Unknown, Realtime, Theoretical };
struct Passage {
  uint16_t minutes = 0;
  Source source = Source::Unknown;
  bool atStop = false;
};
struct Departures {
  Passage passages[MAX_PASSAGES] = {};
  size_t count = 0;
  bool noService = false;

  void add(const Passage& passage) {
    size_t pos = 0;
    while (pos < count && passages[pos].minutes <= passage.minutes) ++pos;
    if (pos >= MAX_PASSAGES) return;
    if (count < MAX_PASSAGES) ++count;
    for (size_t i = count - 1; i > pos; --i) passages[i] = passages[i - 1];
    passages[pos] = passage;
  }
};
struct Row : Departures {
  char line[40] = {};
  char stop[80] = {};
  char direction[192] = {};
  char message[160] = {};
  uint32_t lineId = 0;
};
struct Tag {
  const char* begin = nullptr;
  const char* name = nullptr;
  size_t nameSize = 0;
  const char* attrs = nullptr;
  const char* end = nullptr;
  bool closing = false;
  bool selfClosing = false;
};
struct Element {
  Tag tag;
  const char* begin = nullptr;
  const char* end = nullptr;
  const char* after = nullptr;
};

inline bool equalName(const char* a, size_t n, const char* b) {
  if (n != strlen(b)) return false;
  for (size_t i = 0; i < n; ++i)
    if (tolower(static_cast<unsigned char>(a[i])) != tolower(static_cast<unsigned char>(b[i]))) return false;
  return true;
}
inline bool named(const Tag& tag, const char* name) { return equalName(tag.name, tag.nameSize, name); }
inline bool copyText(const char* start, const char* end, char* out, size_t capacity) {
  const size_t n = static_cast<size_t>(end - start);
  if (n >= capacity) return false;
  memcpy(out, start, n);
  out[n] = 0;
  return true;
}
inline void normalize(char* text) {
  size_t w = 0;
  bool space = false;
  for (size_t r = 0; text[r]; ++r) {
    if (isspace(static_cast<unsigned char>(text[r]))) { space = w > 0; continue; }
    if (space) text[w++] = ' ';
    text[w++] = text[r];
    space = false;
  }
  text[w] = 0;
}
inline void decodeEntities(char* text) {
  struct Entity { const char* name; uint32_t code; };
  static const Entity entities[] = {
    {"amp",38}, {"lt",60}, {"gt",62}, {"quot",34}, {"apos",39}, {"nbsp",32},
    {"eacute",233}, {"Eacute",201}, {"egrave",232}, {"ecirc",234}, {"euml",235},
    {"agrave",224}, {"acirc",226}, {"auml",228}, {"ccedil",231}, {"Ccedil",199},
    {"icirc",238}, {"iuml",239}, {"ocirc",244}, {"ouml",246}, {"oelig",339},
    {"ugrave",249}, {"ucirc",251}, {"uuml",252}
  };
  size_t r = 0, w = 0;
  while (text[r]) {
    if (static_cast<unsigned char>(text[r]) == 0xC2 && static_cast<unsigned char>(text[r + 1]) == 0xA0) {
      text[w++] = ' '; r += 2; continue;
    }
    uint32_t cp = 0;
    size_t consumed = 0;
    if (text[r] == '&') {
      const char* semi = strchr(text + r + 1, ';');
      if (semi && semi - (text + r) < 32) {
        char entity[32];
        copyText(text + r + 1, semi, entity, sizeof(entity));
        if (entity[0] == '#') {
          const bool hex = entity[1] == 'x' || entity[1] == 'X';
          char* end;
          const char* first = entity + (hex ? 2 : 1);
          const unsigned long value = strtoul(first, &end, hex ? 16 : 10);
          if (end != first && *end == 0 && value > 0 && value <= 0x10ffff && !(value >= 0xd800 && value <= 0xdfff)) cp = value;
        } else {
          for (const auto& e : entities) if (strcmp(entity, e.name) == 0) { cp = e.code; break; }
        }
        if (cp) consumed = static_cast<size_t>(semi - (text + r)) + 1;
      }
    }
    if (!consumed) { text[w++] = text[r++]; continue; }
    r += consumed;
    if (cp == 160) cp = 32;
    if (cp < 0x80) text[w++] = static_cast<char>(cp);
    else if (cp < 0x800) {
      text[w++] = static_cast<char>(0xc0 | (cp >> 6));
      text[w++] = static_cast<char>(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
      text[w++] = static_cast<char>(0xe0 | (cp >> 12));
      text[w++] = static_cast<char>(0x80 | ((cp >> 6) & 63));
      text[w++] = static_cast<char>(0x80 | (cp & 63));
    } else {
      text[w++] = static_cast<char>(0xf0 | (cp >> 18));
      text[w++] = static_cast<char>(0x80 | ((cp >> 12) & 63));
      text[w++] = static_cast<char>(0x80 | ((cp >> 6) & 63));
      text[w++] = static_cast<char>(0x80 | (cp & 63));
    }
  }
  text[w] = 0;
}

inline bool nextTag(const char*& cursor, const char* end, Tag& tag) {
  const char* start = static_cast<const char*>(memchr(cursor, '<', end - cursor));
  if (!start) { cursor = end; return false; }
  char quote = 0;
  const char* close = start + 1;
  for (; close < end; ++close) {
    if (quote) { if (*close == quote) quote = 0; }
    else if (*close == '\'' || *close == '"') quote = *close;
    else if (*close == '>') break;
  }
  if (close == end) { cursor = end; return false; }
  tag = Tag{};
  tag.begin = start;
  tag.end = close + 1;
  const char* name = start + 1;
  if (*name == '/') { tag.closing = true; ++name; }
  while (name < close && isspace(static_cast<unsigned char>(*name))) ++name;
  tag.name = name;
  while (name < close && (isalnum(static_cast<unsigned char>(*name)) || *name == '-')) ++name;
  tag.nameSize = static_cast<size_t>(name - tag.name);
  tag.attrs = name;
  const char* last = close;
  while (last > name && isspace(static_cast<unsigned char>(last[-1]))) --last;
  tag.selfClosing = last > name && last[-1] == '/';
  cursor = tag.end;
  return true;
}
inline bool attribute(const Tag& tag, const char* key, char* out, size_t capacity) {
  const char* p = tag.attrs;
  const char* end = tag.end - 1;
  out[0] = 0;
  while (p < end) {
    while (p < end && (isspace(static_cast<unsigned char>(*p)) || *p == '/')) ++p;
    const char* name = p;
    while (p < end && !isspace(static_cast<unsigned char>(*p)) && *p != '=' && *p != '/') ++p;
    const size_t nameSize = p - name;
    while (p < end && isspace(static_cast<unsigned char>(*p))) ++p;
    if (p == end || *p != '=') { if (!nameSize && p < end) ++p; continue; }
    ++p;
    while (p < end && isspace(static_cast<unsigned char>(*p))) ++p;
    const char quote = p < end && (*p == '\'' || *p == '"') ? *p++ : 0;
    const char* value = p;
    if (quote) while (p < end && *p != quote) ++p;
    else while (p < end && !isspace(static_cast<unsigned char>(*p))) ++p;
    const char* valueEnd = p;
    if (!quote && tag.selfClosing && valueEnd == end && valueEnd > value && valueEnd[-1] == '/') --valueEnd;
    if (equalName(name, nameSize, key)) return copyText(value, valueEnd, out, capacity);
    if (quote && p < end) ++p;
  }
  return false;
}
inline bool hasClass(const Tag& tag, const char* wanted) {
  char classes[192];
  if (!attribute(tag, "class", classes, sizeof(classes))) return false;
  const char* p = classes;
  const size_t size = strlen(wanted);
  while (*p) {
    while (*p && isspace(static_cast<unsigned char>(*p))) ++p;
    const char* start = p;
    while (*p && !isspace(static_cast<unsigned char>(*p))) ++p;
    if (static_cast<size_t>(p - start) == size && memcmp(start, wanted, size) == 0) return true;
  }
  return false;
}
inline bool elementContent(const Tag& open, const char* end, Element& result) {
  result.tag = open;
  result.begin = open.end;
  if (open.selfClosing) { result.end = result.after = open.end; return true; }
  size_t depth = 1;
  const char* p = open.end;
  Tag next;
  while (nextTag(p, end, next)) {
    if (!equalName(next.name, next.nameSize, "span") && !equalName(next.name, next.nameSize, "strong") && !equalName(next.name, next.nameSize, "a")) continue;
    if (next.nameSize != open.nameSize || !equalName(next.name, next.nameSize, named(open,"span") ? "span" : named(open,"strong") ? "strong" : "a")) continue;
    if (next.closing) {
      if (--depth == 0) { result.end = next.begin; result.after = next.end; return true; }
    } else if (!next.selfClosing) ++depth;
  }
  return false;
}
inline bool findElement(const char* begin, const char* end, const char* name,
                        const char* klass, Element& result) {
  const char* p = begin;
  Tag tag;
  while (nextTag(p, end, tag)) {
    if (!tag.closing && named(tag, name) && (!klass || hasClass(tag, klass))) return elementContent(tag, end, result);
  }
  return false;
}
inline bool containsClass(const Element& element, const char* klass) {
  const char* p = element.begin;
  Tag tag;
  while (nextTag(p, element.end, tag)) if (!tag.closing && hasClass(tag, klass)) return true;
  return false;
}
inline bool plainText(const Element& element, char* out, size_t capacity) {
  size_t used = 0;
  const char* p = element.begin;
  while (p < element.end) {
    if (*p == '<') {
      Tag tag;
      if (!nextTag(p, element.end, tag)) return false;
      if (used + 1 >= capacity) return false;
      out[used++] = ' ';
    } else {
      if (used + 1 >= capacity) return false;
      out[used++] = *p++;
    }
  }
  out[used] = 0;
  decodeEntities(out);
  normalize(out);
  return true;
}

inline bool parseMinutes(char* text, bool atStop, uint16_t& minutes) {
  normalize(text);
  size_t length = strlen(text);
  while (length && (text[length - 1] == '*' || isspace(static_cast<unsigned char>(text[length - 1])))) text[--length] = 0;
  if (!length) { minutes = 0; return atStop; }
  if (!isdigit(static_cast<unsigned char>(text[0]))) return false;
  char* p;
  const long first = strtol(text, &p, 10);
  if (first < 0 || first > 4320) return false;
  while (isspace(static_cast<unsigned char>(*p))) ++p;
  if (strncmp(p, "min", 3) == 0) {
    p += 3;
    while (isspace(static_cast<unsigned char>(*p))) ++p;
    if (*p) return false;
    minutes = static_cast<uint16_t>(first);
    return true;
  }
  if (*p++ != 'h' || first > 72) return false;
  while (isspace(static_cast<unsigned char>(*p))) ++p;
  if (!isdigit(static_cast<unsigned char>(*p))) return false;
  char* after;
  const long remainder = strtol(p, &after, 10);
  while (isspace(static_cast<unsigned char>(*after))) ++after;
  if (*after || remainder < 0 || remainder > 59 || first * 60 + remainder > 4320) return false;
  minutes = static_cast<uint16_t>(first * 60 + remainder);
  return true;
}

class Parser {
public:
  Row rows[MAX_ROWS] = {};
  size_t count = 0;

  // Reutiliser le meme parseur sans gros objet temporaire sur la pile de l'ESP32.
  void reset() {
    for (auto& row : rows) row = Row{};
    count = 0;
    row_[0] = tag_[0] = 0;
    rowSize_ = tagSize_ = bytes_ = largestRow_ = 0;
    quote_ = 0;
    inTag_ = inRow_ = inList_ = seenList_ = listClosed_ = false;
    error_ = nullptr;
  }

  bool feed(uint8_t byte) {
    if (error_) return false;
    if (byte == 0) return fail("Caractere NUL inattendu dans le HTML");
    if (bytes_ >= MAX_BODY) return fail("Reponse superieure a 32768 octets");
    ++bytes_;
    const char c = static_cast<char>(byte);
    if (inRow_) {
      if (rowSize_ + 1 >= sizeof(row_)) return fail("Bloc ligne/direction trop long");
      row_[rowSize_++] = c;
      row_[rowSize_] = 0;
    }
    if (!inTag_) {
      if (c != '<') return true;
      inTag_ = true;
      tagSize_ = 0;
      quote_ = 0;
    }
    if (tagSize_ + 1 >= sizeof(tag_)) return fail("Balise HTML trop longue");
    tag_[tagSize_++] = c;
    tag_[tagSize_] = 0;
    if (quote_) { if (c == quote_) quote_ = 0; return true; }
    if (c == '\'' || c == '"') { quote_ = c; return true; }
    if (c != '>') return true;
    inTag_ = false;
    Tag tag;
    const char* cursor = tag_;
    if (!nextTag(cursor, tag_ + tagSize_, tag)) return fail("Balise HTML invalide");
    if (named(tag, "ul")) {
      if (tag.closing) {
        if (!inList_ || inRow_) return fail("Liste HTML mal fermee");
        inList_ = false;
        listClosed_ = true;
      } else {
        if (seenList_) return fail("Structure de liste inattendue");
        inList_ = seenList_ = true;
      }
    } else if (named(tag, "li")) {
      if (tag.closing) {
        if (!inRow_) return fail("Ligne HTML mal fermee");
        if (!parseRow()) return false;
        if (rowSize_ > largestRow_) largestRow_ = rowSize_;
        inRow_ = false;
      } else {
        if (!inList_ || inRow_) return fail("Structure de ligne inattendue");
        inRow_ = true;
        rowSize_ = 0;
        row_[0] = 0;
      }
    }
    return true;
  }
  bool finish() {
    if (error_) return false;
    if (inTag_ || inRow_ || inList_) return fail("HTML tronque");
    if (!seenList_ || !listClosed_ || !count) return fail("Format de reponse Stan non reconnu");
    return true;
  }
  const char* error() const { return error_ ? error_ : ""; }
  size_t bytes() const { return bytes_; }
  size_t largestRow() const { return largestRow_; }

private:
  char row_[4096] = {};
  char tag_[768] = {};
  size_t rowSize_ = 0, tagSize_ = 0, bytes_ = 0, largestRow_ = 0;
  char quote_ = 0;
  bool inTag_ = false, inRow_ = false, inList_ = false;
  bool seenList_ = false, listClosed_ = false;
  const char* error_ = nullptr;

  bool fail(const char* message) { if (!error_) error_ = message; return false; }
  bool parseRow() {
    if (count >= MAX_ROWS) return fail("Trop de lignes dans la reponse");
    Row row;
    const char* end = row_ + rowSize_;
    Element line, destination, stop;
    if (!findElement(row_, end, "span", "tpsreel-ligne", line) ||
        !findElement(row_, end, "span", "tpsreel-destination", destination) ||
        !findElement(destination.begin, destination.end, "strong", nullptr, stop))
      return fail("Identite de ligne, arret ou direction absente");
    char style[512], identifier[64], destinationText[320];
    if (!attribute(line.tag, "style", style, sizeof(style))) return fail("Pictogramme de ligne absent");
    decodeEntities(style);
    const char* path = strstr(style, "/pictolignes/");
    if (!path) return fail("Nom de ligne absent");
    path += strlen("/pictolignes/");
    const char* png = strstr(path, ".png");
    if (!png || png == path || !copyText(path, png, row.line, sizeof(row.line))) return fail("Nom de ligne invalide");
    if (attribute(line.tag, "id", identifier, sizeof(identifier)) && strncmp(identifier, "ui-ligne-", 9) == 0)
      row.lineId = static_cast<uint32_t>(strtoul(identifier + 9, nullptr, 10));
    if (!plainText(stop, row.stop, sizeof(row.stop)) || !row.stop[0] ||
        !plainText(destination, destinationText, sizeof(destinationText))) return fail("Libelle trop long ou absent");
    const char* direction = strstr(destinationText, "Direction ");
    if (!direction || !direction[10] || !copyText(direction + 10, destinationText + strlen(destinationText), row.direction, sizeof(row.direction)))
      return fail("Direction absente ou trop longue");

    const char* cursor = row_;
    Tag anchorTag;
    size_t anchorCount = 0;
    while (nextTag(cursor, end, anchorTag)) {
      if (anchorTag.closing || !named(anchorTag, "a") || !hasClass(anchorTag, "tpsreel-temps-item")) continue;
      Element anchor;
      if (!elementContent(anchorTag, end, anchor)) return fail("Balise de passage non fermee");
      ++anchorCount;
      Passage passage;
      const bool realtime = containsClass(anchor, "icon-wifi2");
      const bool theoretical = containsClass(anchor, "tpsreel-temps-item-tpstheorique");
      passage.atStop = containsClass(anchor, "icon-car1");
      if (realtime && theoretical) return fail("Marqueurs temps reel/theorique contradictoires");
      passage.source = realtime ? Source::Realtime : theoretical ? Source::Theoretical : Source::Unknown;
      char text[80];
      if (!plainText(anchor, text, sizeof(text)) || !parseMinutes(text, passage.atStop, passage.minutes))
        return fail("Duree d'attente non reconnue");
      row.add(passage);
      cursor = anchor.after;
    }
    Element noData;
    row.noService = findElement(row_, end, "span", "tpsreel-nodata-temps", noData);
    if (row.noService) {
      if (anchorCount || !plainText(noData, row.message, sizeof(row.message))) return fail("Message d'absence incoherent");
    } else if (!anchorCount) return fail("Passages absents sans message explicite");
    rows[count++] = row;
    return true;
  }
};

} // namespace stan
