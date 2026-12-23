// What a building is for the light. Its picture shows a block that stands on a rectangle turned by 45 degrees, so much of the
// picture's height is depth: a point x to the right, d behind the front corner and z up is drawn at the height d / 2 + z.
// (Taken for a card as tall as its picture, a market stall threw the shadow of a tower, onto ground that is in plain view.)
struct Body {
	float xf, d0, l, r, h;  // the front corner: x, how far behind the foot line; the widths to its left and right; the greatest height
	std::vector<V3> v;      // triangles: x, depth behind the foot line, height; picture px
};

// solid(x, up): is there something x px from the left, up px over the lowest row; foot: the foot line over the lowest row
template <class F> static Body make_body(int w, int h, float foot, F solid)
{
	const int S = 2, W = std::max((w + S - 1) / S, 1), H = std::max((h + S - 1) / S, 1);
	std::vector<uint8_t> m((size_t)W * H);
	std::vector<float> e((size_t)W * H);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) m[(size_t)y * W + x] = solid(x * S, y * S) || solid(x * S + 1, y * S + 1);
	auto fill = [&](size_t at, size_t step, int n, int gap) { // small holes: windows, between goods
		for (int i = 0, last = -1; i < n; i++)
			if (m[at + i * step]) {
				if (last >= 0 && i - last <= gap) for (int k = last + 1; k < i; k++) m[at + k * step] = 1;
				last = i;
			}
	};
	for (int x = 0; x < W; x++) fill(x, W, H, 6);
	for (int y = 0; y < H; y++) fill((size_t)y * W, 1, W, 5);
	for (int y = 0; y < H; y++) // px to the nearer end of the solid run: the thing is about as deep as it is wide there
		for (int x = 0; x < W;) {
			if (!m[(size_t)y * W + x]) { x++; continue; }
			int x1 = x;
			while (x1 < W && m[(size_t)y * W + x1]) x1++;
			for (int k = x; k < x1; k++) e[(size_t)y * W + k] = (float)S * (std::min(k - x, x1 - 1 - k) + 1);
			x = x1;
		}
	// the front corner: the lower edge rises from it to both sides, 1 in 2
	std::vector<float> low(W, -1.f), rest;
	for (int x = 0; x < W; x++)
		for (int y = 0; y < H; y++) if (m[(size_t)y * W + x]) { low[x] = (float)y * S; break; }
	float best = 1e30f, base = 0;
	int xf = W / 2;
	for (int c = W / 10; c <= W - 1 - W / 10; c++) {
		rest.clear();
		for (int x = 0; x < W; x++) if (low[x] >= 0) rest.push_back(low[x] - abs(x - c) * S / 2.f);
		if (rest.empty()) break;
		std::nth_element(rest.begin(), rest.begin() + rest.size() / 2, rest.end());
		const float mid = rest[rest.size() / 2];
		float sum = 0;
		for (float q : rest) sum += std::min(fabsf(q - mid), 40.f);
		if (sum < best) best = sum, xf = c, base = mid;
	}
	int x0 = xf, x1 = xf; // as far as it reaches the ground (a mill's sails do not)
	for (int x = 0; x < W; x++)
		if (low[x] >= 0 && low[x] - base - abs(x - xf) * S / 2.f < 24) x0 = std::min(x0, x), x1 = std::max(x1, x);
	Body b;
	b.xf = (xf + .5f) * S, b.l = std::max((xf - x0 + .5f) * S, 8.f), b.r = std::max((x1 - xf + .5f) * S, 8.f), b.d0 = 2 * (base - foot), b.h = 0;
	// heights over the footprint: at every point as high as the picture allows, seen from there and from its mirror place
	// (or the front of a flat roof would rise to the picture's top), and no deeper than it is wide
	auto height = [&](float x, float d) {
		const float df = fabsf(x), db = std::min(2 * b.r - x, 2 * b.l + x), dm = (df + db) / 2, mir = std::max(d, df + db - d) / 2;
		const int cx = (int)floorf((b.xf + x) / S);
		if (cx < 0 || cx >= W) return 0.f;
		float z = 0;
		for (;; z += S) {
			const int a = (int)floorf((base + d / 2 + z) / S) + 1, q = (int)floorf((base + mir + z) / S);
			if (a < 0 && q < 0) continue;
			if (q >= H || q < 0 || !m[(size_t)q * W + cx] || (a >= 0 && !m[(size_t)a * W + cx]) || fabsf(d - dm) > e[(size_t)q * W + cx] * 1.2f + 10) break;
		}
		return z;
	};
	const int N = std::clamp((int)((b.l + b.r) / 20), 4, 14);
	std::vector<V3> g((size_t)(N + 1) * (N + 1));
	for (int j = 0; j <= N; j++)
		for (int i = 0; i <= N; i++) {
			float z = 0;
			for (int k = 0; k < 9; k++) { // (thin spires between the points count too)
				const float u = std::clamp((i + (k % 3 - 1) / 3.f) / N, .03f, .97f) * 2 * b.r, v = std::clamp((j + (k / 3 - 1) / 3.f) / N, .03f, .97f) * 2 * b.l;
				z = std::max(z, height((u - v) / 2, (u + v) / 2));
			}
			const float u = 2 * b.r * i / N, v = 2 * b.l * j / N;
			g[(size_t)j * (N + 1) + i] = { (u - v) / 2, b.d0 + (u + v) / 2, z };
			b.h = std::max(b.h, z);
		}
	auto quad = [&](V3 p, V3 q, V3 r, V3 s) { b.v.insert(b.v.end(), { p, q, r, p, r, s }); };
	auto G = [&](int i, int j) { return g[(size_t)j * (N + 1) + i]; };
	auto wall = [&](V3 p, V3 q) { if (p.z + q.z > 0) quad({ p.x, p.y, -16 }, { q.x, q.y, -16 }, q, p); };
	for (int j = 0; j < N; j++)
		for (int i = 0; i < N; i++)
			if (G(i, j).z + G(i + 1, j).z + G(i, j + 1).z + G(i + 1, j + 1).z > 0) quad(G(i, j), G(i + 1, j), G(i + 1, j + 1), G(i, j + 1));
	for (int k = 0; k < N; k++) wall(G(k, 0), G(k + 1, 0)), wall(G(N, k), G(N, k + 1)), wall(G(k + 1, N), G(k, N)), wall(G(0, k + 1), G(0, k));
	return b;
}

static bool body_check() // (tests) the picture of a box of known size gives that box (and a roof that rises to its middle: + 60 / 2)
{
	const float L = 60, R = 100, Z = 50;
	const Body b = make_body(160, 130, 20, [&](int x, int up) {
		const float q = x + .5f - L, df = fabsf(q), db = std::min(2 * R - q, 2 * L + q);
		return up >= df / 2 && up <= db / 2 + Z;
	});
	return fabsf(b.xf - L) < 5 && fabsf(b.l - L) < 6 && fabsf(b.r - R) < 6 && fabsf(b.d0 + 40) < 8 && fabsf(b.h - Z - L / 2) < 6;
}
