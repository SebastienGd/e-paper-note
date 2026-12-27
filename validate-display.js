// Glyph advances from the firmware font; keep wrapping consistent with the device.
const widths = [5, 7, 8, 14, 11, 16, 15, 5, 7, 7, 8, 14, 5, 6, 5, 6, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 6, 6, 14, 14, 14, 9, 17, 12, 12, 13, 14, 12, 12, 14, 15, 7, 7, 13, 11, 17, 15, 14, 11, 14, 13, 12, 11, 14, 12, 17, 12, 11, 12, 7, 6, 7, 14, 8, 8, 10, 11, 10, 11, 10, 6, 11, 11, 5, 5, 10, 5, 16, 11, 10, 11, 11, 8, 9, 7, 11, 10, 15, 10, 10, 9, 11, 6, 11, 14];
export function messageError(message) {
  const text = message.content.trim(), author = (message.author || "").trim();
  if (!text || text.length > 80) return "Write a quote of 1–80 characters.";
  if (/[^ -~]/.test(text + author)) return "Use plain letters, numbers and punctuation supported by the display (no accents or emoji).";
  if (author.length > 40) return "Keep the person's name to 40 characters or fewer.";
  if ([...author].reduce((sum, c) => sum + Math.ceil(widths[c.charCodeAt(0) - 32] * 2 / 3), 0) > 232)
    return "The person's name is too wide for the display. Use a shorter name.";
  for (const value of [message.quote_date, message.display_date]) {
    if (!value) continue;
    if (!/^[0-9]{4}-[0-9]{2}-[0-9]{2}$/.test(value) || value.startsWith("0000")) return "Choose a valid date.";
    const parsed = new Date(value + "T00:00:00Z");
    if (!Number.isFinite(parsed.getTime()) || parsed.toISOString().slice(0, 10) !== value) return "Choose a valid date.";
  }
  let cursor = 0, lines = 0;
  while (cursor < text.length) {
    while (text[cursor] === " ") cursor++;
    if (cursor === text.length) break;
    if (++lines > 4) return "This quote is too wide for four lines. Shorten it to fit the display.";
    let width = 0, gap = -1;
    while (cursor < text.length) {
      const c = text[cursor], w = widths[c.charCodeAt(0) - 32];
      if (c === " ") gap = cursor;
      if (width + w > 232) { if (gap >= 0) cursor = gap; break; }
      width += w;
      cursor++;
    }
  }
  return "";
}
