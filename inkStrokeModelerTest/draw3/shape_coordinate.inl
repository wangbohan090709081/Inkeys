// 坐标与函数预设：以 start..end 矩形定义域与值域，采样成折线部件。
// 在 shape_core.cpp 的私有命名空间中引入；所有图形只产生 Polyline 部件，
// 复用既有的命中测试、渲染与序列化路径，不新增 Kind 或参数变体。
struct CoordinateBounds
{
	float l = 0, t = 0, r = 0, b = 0;
};
bool CoordinateBoundsOf(const Construction& c, CoordinateBounds& out)
{
	if (!Finite(c.start) || !Finite(c.end)) return false;
	out.l = std::min(c.start.x, c.end.x);
	out.r = std::max(c.start.x, c.end.x);
	out.t = std::min(c.start.y, c.end.y);
	out.b = std::max(c.start.y, c.end.y);
	return out.r - out.l > 1.0e-4f && out.b - out.t > 1.0e-4f;
}
size_t CoordinateSamples(float span, float tolerance)
{
	const float step = std::max(tolerance, 0.5f);
	const size_t count = static_cast<size_t>(std::ceil(span / step)) + 1;
	return std::min<size_t>(std::max<size_t>(count, 24), 1024);
}
void AddPolylinePart(ShapeObject& out, std::vector<Vec2> points)
{
	if (points.size() < 2) return;
	ShapePart part;
	part.id = static_cast<uint32_t>(out.parts.size()) + 1;
	part.kind = Kind::Polyline;
	part.geometry.vertices = std::move(points);
	out.parts.push_back(std::move(part));
}
void AddSegmentPart(ShapeObject& out, Vec2 a, Vec2 b)
{
	if (!Finite(a) || !Finite(b) || Distance(a, b) <= 1.0e-4f) return;
	AddPolylinePart(out, std::vector<Vec2>{ a, b });
}
void AddArrowHead(ShapeObject& out, Vec2 tip, Vec2 direction, float size)
{
	const float length = std::hypot(direction.x, direction.y);
	if (!(length > 0) || !(size > 0)) return;
	const Vec2 unit{ direction.x / length, direction.y / length };
	const Vec2 normal{ -unit.y, unit.x };
	const Vec2 base{ tip.x - unit.x * size, tip.y - unit.y * size };
	AddPolylinePart(out, std::vector<Vec2>{ { base.x + normal.x * size * .5f, base.y + normal.y * size * .5f }, tip,
		{ base.x - normal.x * size * .5f, base.y - normal.y * size * .5f } });
}
template <typename Fn>
void AddCurvePart(ShapeObject& out, const CoordinateBounds& box, float tolerance, Fn fn)
{
	const size_t count = CoordinateSamples(box.r - box.l, tolerance);
	std::vector<Vec2> points;
	points.reserve(count);
	for (size_t i = 0; i < count; ++i)
	{
		const float u = count > 1 ? static_cast<float>(i) / static_cast<float>(count - 1) : 0.0f;
		const float x = box.l + (box.r - box.l) * u;
		float y = 0;
		if (!fn(x, y) || !Finite(y)) return;
		points.push_back({ x, std::clamp(y, box.t, box.b) });
	}
	AddPolylinePart(out, std::move(points));
}
bool ExpandCoordinateFunction(const Construction& c, const ShapeStyle& style, ShapeObject& out,
	std::string& error, float tolerance)
{
	CoordinateBounds box;
	if (!CoordinateBoundsOf(c, box)) { error = "empty coordinate function"; return false; }
	if (!Finite(tolerance) || !(tolerance > 0)) { error = "invalid coordinate tolerance"; return false; }
	// 坐标系与函数曲线都是开放式描边，不参与填充。
	if (!style.stroke || style.fill) { error = "coordinate function requires stroke only"; return false; }
	const float w = box.r - box.l, h = box.b - box.t;
	const float cx = box.l + w * .5f, cy = box.t + h * .5f;
	out.kind = Kind::Compound;
	out.creationMode = CreationMode::Drag;
	out.geometry = Geometry{};
	out.parts.clear();
	switch (c.tool.preset)
	{
	case PresetKind::NumberLine:
	{
		AddSegmentPart(out, { box.l, cy }, { box.r, cy });
		const int ticks = 10;
		const float tick = h * .12f;
		for (int i = 0; i <= ticks; ++i)
		{
			const float x = box.l + w * static_cast<float>(i) / static_cast<float>(ticks);
			AddSegmentPart(out, { x, cy - tick }, { x, cy + tick });
		}
		AddArrowHead(out, { box.r, cy }, { 1, 0 }, std::min(w, h) * .06f);
		break;
	}
	case PresetKind::Cartesian:
	{
		AddSegmentPart(out, { box.l, cy }, { box.r, cy });
		AddSegmentPart(out, { cx, box.t }, { cx, box.b });
		const float head = std::min(w, h) * .06f;
		AddArrowHead(out, { box.r, cy }, { 1, 0 }, head);
		AddArrowHead(out, { cx, box.t }, { 0, -1 }, head);
		break;
	}
	case PresetKind::Grid:
	{
		const int lines = 10;
		for (int i = 0; i <= lines; ++i)
		{
			const float ratio = static_cast<float>(i) / static_cast<float>(lines);
			AddSegmentPart(out, { box.l + w * ratio, box.t }, { box.l + w * ratio, box.b });
			AddSegmentPart(out, { box.l, box.t + h * ratio }, { box.r, box.t + h * ratio });
		}
		break;
	}
	case PresetKind::CoordinatePoint:
	{
		const float size = std::min(w, h) * .18f;
		AddSegmentPart(out, { cx - size, cy }, { cx + size, cy });
		AddSegmentPart(out, { cx, cy - size }, { cx, cy + size });
		const int count = 24;
		std::vector<Vec2> ring;
		ring.reserve(count + 1);
		for (int i = 0; i < count; ++i)
		{
			const double angle = 2.0 * kPi * static_cast<double>(i) / static_cast<double>(count);
			ring.push_back({ cx + static_cast<float>(std::cos(angle)) * size,
				cy + static_cast<float>(std::sin(angle)) * size });
		}
		ring.push_back(ring.front());
		AddPolylinePart(out, std::move(ring));
		break;
	}
	case PresetKind::Parabola:
		AddCurvePart(out, box, tolerance, [&](float x, float& y)
		{
			const float ratio = (x - cx) / (w * .5f);
			y = box.t + h * (1.0f - ratio * ratio);
			return true;
		});
		break;
	case PresetKind::Reciprocal:
	{
		// 双曲线两支分别位于第一、第三象限，渐近线为坐标轴。
		const double halfWidth = double(w) * .5;
		const double scale = double(w) * double(h) / 16.0;
		const size_t count = CoordinateSamples(w * .5f, tolerance);
		std::vector<Vec2> right, left;
		right.reserve(count);
		left.reserve(count);
		for (size_t i = 0; i < count; ++i)
		{
			const double u = count > 1 ? static_cast<double>(i) / static_cast<double>(count - 1) : 0.0;
			const double offset = halfWidth * std::pow(0.08, u);
			const double dy = scale / offset;
			right.push_back({ static_cast<float>(cx + offset),
				static_cast<float>(std::clamp(double(cy) + dy, double(box.t), double(box.b))) });
			left.push_back({ static_cast<float>(cx - offset),
				static_cast<float>(std::clamp(double(cy) - dy, double(box.t), double(box.b))) });
		}
		AddPolylinePart(out, std::move(right));
		AddPolylinePart(out, std::move(left));
		break;
	}
	case PresetKind::Hyperbola:
	{
		// 标准式 x²/a² - y²/b² = 1：a 取定义域半宽的 3/20，b 由“右端点恰好落在值域边界”反解，
		// 这样曲线在 box 内自然收束，不需要钳制 y——旧实现用固定 b 再 clamp，两端被压成水平直线。
		const double halfW = double(w) * .5;
		const double a = halfW * .3;
		const double bAxis = (double(h) * .5) * a / std::sqrt((std::max)(halfW * halfW - a * a, 1e-6));
		const double limit = std::acosh((std::max)(halfW / a, 1.0001));
		// x²/a² - y²/b² = 1 的两支：每支由上下两段弧组成，共 4 条折线。
		const size_t count = CoordinateSamples(w, tolerance);
		for (int branch = 0; branch < 2; ++branch)
		{
			const double signX = branch == 0 ? 1.0 : -1.0;
			for (int half = 0; half < 2; ++half)
			{
				const double signY = half == 0 ? -1.0 : 1.0;
				std::vector<Vec2> arc;
				arc.reserve(count);
				for (size_t i = 0; i < count; ++i)
				{
					const double u = count > 1 ? static_cast<double>(i) / static_cast<double>(count - 1) : 0.0;
					const double t = limit * u;
					const double dx = a * std::cosh(t);
					const double dy = bAxis * std::sinh(t);
					arc.push_back({ static_cast<float>(cx + signX * dx),
						static_cast<float>(cy + signY * dy) });
				}
				AddPolylinePart(out, std::move(arc));
			}
		}
		break;
	}
	case PresetKind::Sine:
		AddCurvePart(out, box, tolerance, [&](float x, float& y)
		{
			const double phase = 4.0 * kPi * double(x - box.l) / double(w);
			y = cy - static_cast<float>(std::sin(phase)) * h * .35f;
			return true;
		});
		break;
	case PresetKind::Cosine:
		AddCurvePart(out, box, tolerance, [&](float x, float& y)
		{
			const double phase = 4.0 * kPi * double(x - box.l) / double(w);
			y = cy - static_cast<float>(std::cos(phase)) * h * .35f;
			return true;
		});
		break;
	case PresetKind::Tangent:
	{
		// 正切在每个 π/2 处断开，按半周期分段落笔。
		const int segments = 3;
		for (int s = 0; s < segments; ++s)
		{
			const double begin = -0.5 * kPi + kPi * static_cast<double>(s);
			const double end = -0.5 * kPi + kPi * static_cast<double>(s + 1);
			const size_t count = CoordinateSamples(w / static_cast<float>(segments), tolerance);
			std::vector<Vec2> points;
			points.reserve(count);
			for (size_t i = 0; i < count; ++i)
			{
				const double u = count > 1 ? static_cast<double>(i) / static_cast<double>(count - 1) : 0.0;
				const double angle = begin + (end - begin) * (0.02 + 0.96 * u);
				const double value = std::tan(angle);
				if (!std::isfinite(value) || std::abs(value) > 8.0) continue;
				const double x = double(box.l) + (double(s) + u) * double(w) / double(segments);
				points.push_back({ static_cast<float>(x),
					static_cast<float>(std::clamp(double(cy) - value * double(h) * .09, double(box.t), double(box.b))) });
			}
			AddPolylinePart(out, std::move(points));
		}
		break;
	}
	case PresetKind::Exponential:
		AddCurvePart(out, box, tolerance, [&](float x, float& y)
		{
			const double u = double(x - box.l) / double(w);
			const double value = (std::exp(3.0 * u) - 1.0) / (std::exp(3.0) - 1.0);
			y = box.b - static_cast<float>(value) * h;
			return true;
		});
		break;
	case PresetKind::Logarithmic:
		AddCurvePart(out, box, tolerance, [&](float x, float& y)
		{
			const double u = double(x - box.l) / double(w);
			const double value = std::log1p(9.0 * u) / std::log(10.0);
			y = box.b - static_cast<float>(value) * h;
			return true;
		});
		break;
	default:
		error = "unsupported coordinate function";
		return false;
	}
	if (out.parts.empty()) { error = "empty coordinate function"; return false; }
	return true;
}
