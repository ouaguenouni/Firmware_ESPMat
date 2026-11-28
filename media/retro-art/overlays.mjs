// Fixed decorations and route lamps. The ESP32 draws the live text over them.
export const vinylTurnFrames = 18;

export function microsillon(p, routes, frame) {
  // A small mark on the original coral label follows the groove around the spindle.
  const angle = (frame % vinylTurnFrames) * 2 * Math.PI / vinylTurnFrames;
  const markX = 19 + Math.round(2 * Math.cos(angle)), markY = 15 + Math.round(2 * Math.sin(angle));
  p.dot(markX, markY, 'l');
  p.dot(19, 15, 'i');
  p.rect(31, 2, 5, 4, 'm'); p.rect(32, 2, 3, 3, 'l'); p.dot(33, 3, 'b');
  p.line(33, 5, 33, 10, 'b'); p.line(32, 5, 32, 10, 'i');
  p.line(32, 10, 29, 16, 'i'); p.line(29, 16, 25, 21, 'i');
  p.line(24, 21, 26, 21, 'g'); p.dot(24, 22, 'k');
  p.rect(34, 1, 30, 30, 'b'); p.rect(35, 2, 28, 28, 'k');
  p.rect(36, 3, 26, 1, 'm'); p.rect(37, 18, 24, 1, 'b'); p.rect(37, 28, 24, 1, 'b');
}

export function motel(p, { c1, onze }, frame) {
  // A warm crescent above the motel roof.
  p.rect(49, 1, 3, 1, 'l');
  p.rect(48, 2, 3, 1, 'w');
  p.rect(47, 3, 3, 2, 'w');
  p.rect(48, 5, 3, 1, 'w');
  p.rect(49, 6, 5, 1, 'l');
  p.rect(51, 5, 4, 1, 'i');
  p.dot(55, 4, 'l');
  // A neon clock inside the blade of the roadside arrow.
  p.rect(1, 8, 21, 9, 'r'); p.rect(1, 9, 21, 7, 'n');
  p.line(20, 6, 28, 12, 'r'); p.line(28, 12, 20, 19, 'r');
  p.line(21, 8, 26, 12, 'f'); p.line(26, 12, 21, 16, 'f');
  const bulbs = [[22, 8], [25, 10], [28, 12], [25, 15], [22, 17]];
  p.dot(...bulbs[Math.floor(frame / 4) % bulbs.length], 'i');
  // Two lit room bays beneath a single folded roof. Each porch lamp illuminates
  // when its own service is less than a minute away.
  p.rect(25, 13, 38, 12, 'p');
  p.line(24, 9, 36, 12, 'i'); p.line(36, 12, 48, 12, 'i'); p.line(48, 12, 63, 7, 'i');
  p.line(48, 13, 63, 8, 'f');
  function room(x, route, seconds, color) {
    p.rect(x, 14, 19, 11, 'n');
    p.rect(x, 14, 19, 5, color); p.rect(x + 3, 13, 12, 7, 't');
    p.centered(route, x + 9, 14, 'w');
    p.rect(x + 16, 15, 2, 2, seconds !== null && seconds < 60 ? 'w' : 'b');
  }
  room(25, 'C1', c1, 'q'); room(45, '11', onze, 'f');
}

export function orbite(p, { c1, onze }, frame) {
  // Alpha, beta and the sky clock form a constellation to the left of Saturn.
  p.line(3, 4, 8, 2, 'b'); p.line(8, 2, 13, 5, 'b');
  p.line(31, 3, 35, 1, 'b'); p.line(35, 1, 39, 4, 'b');
  for (const [x, y] of [[3, 4], [8, 2], [35, 1], [39, 4]]) p.dot(x, y, 'c');
  p.dot(8, 2, 'w'); p.rect(13, 0, 19, 7, 'n');
  function rocket(x, route, seconds, hull, trim, fins, offset) {
    const beat = Math.floor((frame + offset) / 3);
    const lift = seconds === 0 ? 2 : 0;
    const y = 8 - lift;
    p.dot(x, y, fins); p.rect(x - 1, y + 1, 3, 2, fins); p.rect(x - 2, y + 3, 5, 1, fins);
    p.rect(x - 3, y + 4, 7, 1, hull); p.rect(x - 4, y + 5, 9, 2, hull);
    p.rect(x - 1, y + 4, 3, 2, 'b'); p.dot(x - 1, y + 4, 'w');
    p.rect(x - 5, y + 7, 11, 6, hull); p.rect(x + 5, y + 7, 1, 6, trim);
    p.centered(route, x, y + 7, 'n');
    p.rect(x - 4, y + 13, 9, 1, trim); p.rect(x - 3, y + 14, 7, 1, 'b');
    for (let d = 0; d < 4; d++) {
      p.rect(x - 6 - d, y + 11 + d, d + 1, 1, fins);
      p.rect(x + 6, y + 11 + d, d + 1, 1, fins);
    }
    if (seconds !== null) {
      const burning = seconds < 60;
      const flame = burning ? 3 + beat % 2 : 1 + beat % 2;
      p.rect(x - 1, y + 15, 3, Math.min(flame, 2), 's'); p.rect(x, y + 15, 1, flame, 'l');
    }
    // Luminous launch countdown in the structure of the corresponding pad.
    p.rect(x - 11, 25, 23, 7, 'b'); p.rect(x - 10, 26, 21, 5, 'n');
    p.rect(x - 9, 25, 19, 1, trim);
    p.dot(x - 10, 28, seconds !== null && seconds < 60 ? 's' : 'g');
  }
  rocket(18, 'C1', c1, 'i', 'm', 'r', 0);
  rocket(46, '11', onze, 'c', 'g', 'l', 11);
}
