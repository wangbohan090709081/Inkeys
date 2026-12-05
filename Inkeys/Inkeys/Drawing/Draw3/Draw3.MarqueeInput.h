// 白板框选（矩形/套索）与选区整体拖动的纯数据状态机。
//
// 职责边界：
//   * 只做“接触点 → 选区几何 / 拖动位移”的几何与状态推进，不依赖任何 Draw3 模块类型；
//   * 接触快照由 DrawingController 用 ContactInputCoordinator 读取后逐点喂进来；
//   * 不碰 D3D 绘制，不碰文档与历史。
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Inkeys::Drawing::Draw3::Marquee
{
	struct Point
	{
		float x = 0.0f;
		float y = 0.0f;
	};

	struct Box
	{
		float left = 0.0f;
		float top = 0.0f;
		float right = 0.0f;
		float bottom = 0.0f;

		bool Empty() const noexcept { return right <= left || bottom <= top; }
		float Width() const noexcept { return right - left; }
		float Height() const noexcept { return bottom - top; }
	};

	inline Box NormalizedBox(Point a, Point b) noexcept
	{
		Box box;
		box.left = (std::min)(a.x, b.x);
		box.top = (std::min)(a.y, b.y);
		box.right = (std::max)(a.x, b.x);
		box.bottom = (std::max)(a.y, b.y);
		return box;
	}

	inline Box Inflate(const Box& box, float amount) noexcept
	{
		return Box{ box.left - amount, box.top - amount, box.right + amount, box.bottom + amount };
	}

	// 一次框选/拖动会话。生命周期由调用方用 Begin* / Move / End 驱动。
	class Session
	{
	public:
		enum class Mode : uint8_t
		{
			Idle,
			RubberBand, // 拖出新矩形选区
			Lasso,      // 拖出新套索选区
			Drag        // 在已选区域内按下：整体拖动
		};

		bool Active() const noexcept { return mode_ != Mode::Idle; }
		Mode Kind() const noexcept { return mode_; }
		bool LassoMode() const noexcept { return mode_ == Mode::Lasso; }
		bool Dragging() const noexcept { return mode_ == Mode::Drag; }

		// 选区包围盒（输入像素坐标）。
		const Box& SelectionBox() const noexcept { return box_; }
		// 套索折线（输入像素坐标）；矩形模式为空。
		const std::vector<Point>& LassoPath() const noexcept { return path_; }
		// 拖动累计位移（输入像素坐标）。
		Point DragDelta() const noexcept { return dragDelta_; }
		bool DragMoved() const noexcept { return dragMoved_; }
		// 本帧是否发生了可见变化（供调用方决定是否请求重绘）。
		bool Dirty() const noexcept { return dirty_; }
		void ClearDirty() noexcept { dirty_ = false; }

		void Reset() noexcept
		{
			mode_ = Mode::Idle;
			path_.clear();
			box_ = {};
			dragDelta_ = {};
			lastDragPoint_ = {};
			dragMoved_ = false;
			dirty_ = false;
			anchor_ = {};
			last_ = {};
		}

		// 开始拖出新选区。lasso=false 为矩形框选。
		void BeginSelection(Point anchor, bool lasso) noexcept
		{
			Reset();
			mode_ = lasso ? Mode::Lasso : Mode::RubberBand;
			anchor_ = anchor;
			last_ = anchor;
			box_ = NormalizedBox(anchor, anchor);
			if (lasso) path_.push_back(anchor);
			dirty_ = true;
		}

		// 开始整体拖动（按下点已在现有选区内 / 命中集合非空）。
		void BeginDrag(Point anchor) noexcept
		{
			Reset();
			mode_ = Mode::Drag;
			anchor_ = anchor;
			last_ = anchor;
			lastDragPoint_ = anchor;
			dirty_ = true;
		}

		// 推进当前会话。返回 false 表示会话已结束（调用方应做命中测试/提交）。
		bool Move(Point current) noexcept
		{
			switch (mode_)
			{
			case Mode::RubberBand:
			{
				const Box next = NormalizedBox(anchor_, current);
				if (next.left != box_.left || next.top != box_.top ||
					next.right != box_.right || next.bottom != box_.bottom)
				{
					box_ = next;
					dirty_ = true;
				}
				last_ = current;
				return true;
			}
			case Mode::Lasso:
			{
				// 每移动超过 2 像素才追加一个折点，避免轨迹点爆炸。
				const float dx = current.x - last_.x;
				const float dy = current.y - last_.y;
				if (dx * dx + dy * dy >= 4.0f)
				{
					path_.push_back(current);
					last_ = current;
					const Box grown = NormalizedBox(
						Point{ (std::min)(box_.left, current.x), (std::min)(box_.top, current.y) },
						Point{ (std::max)(box_.right, current.x), (std::max)(box_.bottom, current.y) });
					box_ = grown;
					dirty_ = true;
				}
				return true;
			}
			case Mode::Drag:
			{
				dragDelta_.x += current.x - lastDragPoint_.x;
				dragDelta_.y += current.y - lastDragPoint_.y;
				lastDragPoint_ = current;
				if (!dragMoved_ && (std::fabs)(dragDelta_.x) + (std::fabs)(dragDelta_.y) >= 1.0f)
					dragMoved_ = true;
				if (dragMoved_) dirty_ = true;
				return true;
			}
			case Mode::Idle:
			default:
				return false;
			}
		}

		// 结束会话。矩形模式会把包围盒按最小尺寸兜底，避免 0 面积选区。
		void End() noexcept
		{
			if (mode_ == Mode::RubberBand && box_.Empty())
			{
				// 只是点了一下：给一个极小框，交给调用方按“点选”处理。
				box_ = Inflate(box_, 0.5f);
			}
			dirty_ = true;
		}

	private:
		Mode mode_ = Mode::Idle;
		std::vector<Point> path_;
		Box box_ = {};
		Point anchor_ = {};
		Point last_ = {};
		Point dragDelta_ = {};
		Point lastDragPoint_ = {};
		bool dragMoved_ = false;
		bool dirty_ = false;
	};

	// 两个 AABB 是否相交（含边界）。
	inline bool BoxIntersects(const Box& a, const Box& b) noexcept
	{
		if (a.Empty() || b.Empty()) return false;
		return a.right >= b.left && a.left <= b.right && a.bottom >= b.top && a.top <= b.bottom;
	}

	// 射线法：点是否在多边形内。
	inline bool PointInPolygon(std::span<const Point> polygon, Point point) noexcept
	{
		const size_t count = polygon.size();
		if (count < 3) return false;
		bool inside = false;
		for (size_t i = 0, j = count - 1; i < count; j = i++)
		{
			const Point& pi = polygon[i];
			const Point& pj = polygon[j];
			if (((pi.y > point.y) != (pj.y > point.y)) &&
				point.x < (pj.x - pi.x) * (point.y - pi.y) / (pj.y - pi.y) + pi.x)
				inside = !inside;
		}
		return inside;
	}

	// 点到线段的平方距离，用于“点是否压在某条笔迹上”。
	inline float DistanceSquaredToSegment(Point point, Point a, Point b) noexcept
	{
		const float vx = b.x - a.x;
		const float vy = b.y - a.y;
		const float wx = point.x - a.x;
		const float wy = point.y - a.y;
		const float lengthSquared = vx * vx + vy * vy;
		if (lengthSquared <= 0.0f) return wx * wx + wy * wy;
		float t = (wx * vx + wy * vy) / lengthSquared;
		t = (std::clamp)(t, 0.0f, 1.0f);
		const float dx = wx - t * vx;
		const float dy = wy - t * vy;
		return dx * dx + dy * dy;
	}

	// 套索选区是否覆盖笔迹包围盒：包围盒任一角落在多边形内即算命中。
	inline bool PolygonIntersectsBox(std::span<const Point> polygon, const Box& box) noexcept
	{
		if (polygon.size() < 3 || box.Empty()) return false;
		const Point corners[4] = {
			{ box.left, box.top }, { box.right, box.top },
			{ box.right, box.bottom }, { box.left, box.bottom } };
		for (const Point& corner : corners)
			if (PointInPolygon(polygon, corner)) return true;
		// 细长笔迹可能四角全在外、但中段穿过：再测中心点。
		return PointInPolygon(polygon, Point{ (box.left + box.right) * 0.5f, (box.top + box.bottom) * 0.5f });
	}

	// 叠加绘制套索/矩形的边（供调用方喂给 ShapePrimitive）。
	static_assert(sizeof(Point) == 8, "Marquee::Point must stay two floats");
}
