#include "framework.h"
#include "Renderer/Renderer.h"

#include "Renderer/Structures/RendererSprite.h"

using namespace TEN::Renderer::Structures;

// Sprite records of the view: billboards, constrained billboards and 3D quads added by the effect preparation,
// and the final split between batched sprites and sprites drawn with the sorted faces.

namespace TEN::Renderer
{
	// Camera facing billboard. A scale of zero or less means no scaling; size is multiplied by the scale and the color is
	// used for all four corners. The sprite is only queued in the view and drawn later by the scene renderer.
	void Renderer::AddSpriteBillboard(RendererSprite* sprite, const Vector3& pos, const Vector4& color, float orient2D, float scale,
									  Vector2 size, BlendMode blendMode, bool isSoftParticle, RenderView& view, SpriteRenderType renderType)
	{
		if (scale <= 0.0f)
			scale = 1.0f;

		size.x *= scale;
		size.y *= scale;

		auto spr = RendererSpriteToDraw{};

		spr.Type = SpriteType::Billboard;
		spr.Sprite = sprite;
		spr.pos = pos;
		spr.Rotation = orient2D;
		spr.Scale = scale;
		spr.Width = size.x;
		spr.Height = size.y;
		spr.BlendMode = blendMode;
		spr.SoftParticle = isSoftParticle;
		spr.c1 = spr.c2 = spr.c3 = spr.c4 = spr.color = color;
		spr.renderType = renderType;

		view.SpritesToDraw.push_back(spr);
	}

	// Billboard rotating only around the constrain axis.
	void Renderer::AddSpriteBillboardConstrained(RendererSprite* sprite, const Vector3& pos, const Vector4& color, float orient2D,
												 float scale, Vector2 size, BlendMode blendMode, const Vector3& constrainAxis,
												 bool isSoftParticle, RenderView& view, SpriteRenderType renderType)
	{
		if (scale <= 0.0f)
			scale = 1.0f;

		size.x *= scale;
		size.y *= scale;

		auto spr = RendererSpriteToDraw{};

		spr.Type = SpriteType::CustomBillboard;
		spr.Sprite = sprite;
		spr.pos = pos;
		spr.Rotation = orient2D;
		spr.Scale = scale;
		spr.Width = size.x;
		spr.Height = size.y;
		spr.BlendMode = blendMode;
		spr.ConstrainAxis = constrainAxis;
		spr.SoftParticle = isSoftParticle;
		spr.c1 = spr.c2 = spr.c3 = spr.c4 = spr.color = color;
		spr.renderType = renderType;

		view.SpritesToDraw.push_back(spr);
	}

	// Billboard oriented along the look-at axis.
	void Renderer::AddSpriteBillboardConstrainedLookAt(RendererSprite* sprite, const Vector3& pos, const Vector4& color, float orient2D,
		float scale, Vector2 size, BlendMode blendMode, const Vector3& lookAtAxis,
		bool isSoftParticle, RenderView& view, SpriteRenderType renderType)
	{
		if (scale <= 0.0f)
			scale = 1.0f;

		size.x *= scale;
		size.y *= scale;

		auto spr = RendererSpriteToDraw{};

		spr.Type = SpriteType::LookAtBillboard;
		spr.Sprite = sprite;
		spr.pos = pos;
		spr.Rotation = orient2D;
		spr.Scale = scale;
		spr.Width = size.x;
		spr.Height = size.y;
		spr.BlendMode = blendMode;
		spr.LookAtAxis = lookAtAxis;
		spr.SoftParticle = isSoftParticle;
		spr.c1 = spr.c2 = spr.c3 = spr.c4 = spr.color = color;
		spr.renderType = renderType;

		view.SpritesToDraw.push_back(spr);
	}

	// Single color quad: forwards to the per-corner color version with the default render type.
	void Renderer::AddQuad(RendererSprite* sprite, const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Vector3& vertex3,
		const Vector4 color, float orient2D, float scale, Vector2 size, BlendMode blendMode, bool softParticles,
		RenderView& view)
	{
		AddQuad(sprite, vertex0, vertex1, vertex2, vertex3, color, color, color, color, orient2D, scale, size, blendMode, softParticles, view, SpriteRenderType::Default);
	}

	// Textured quad with explicit world space corners and per-corner colors.
	void Renderer::AddQuad(RendererSprite* sprite, const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Vector3& vertex3,
		const Vector4& color0, const Vector4& color1, const Vector4& color2, const Vector4& color3, float orient2D,
		float scale, Vector2 size, BlendMode blendMode, bool isSoftParticle, RenderView& view, SpriteRenderType renderType)
	{
		if (scale <= 0.0f)
			scale = 1.0f;

		size.x *= scale;
		size.y *= scale;

		auto spr = RendererSpriteToDraw{};

		spr.Type = SpriteType::ThreeD;
		spr.Sprite = sprite;
		spr.vtx1 = vertex0;
		spr.vtx2 = vertex1;
		spr.vtx3 = vertex2;
		spr.vtx4 = vertex3;
		spr.c1 = color0;
		spr.c2 = color1;
		spr.c3 = color2;
		spr.c4 = color3;
		spr.Rotation = orient2D;
		spr.Scale = scale;
		spr.Width = size.x;
		spr.Height = size.y;
		spr.BlendMode = blendMode;
		spr.pos = (vertex0 + vertex1 + vertex2 + vertex3) / 4.0f;
		spr.SoftParticle = isSoftParticle;
		spr.renderType = renderType;

		view.SpritesToDraw.push_back(spr);
	}

	// Square quad centred at pos and rotated by the yaw, pitch and roll angles stored in constraintAxis.
	void Renderer::AddQuad(RendererSprite* sprite, const Vector3& pos, const Vector4& color, float orient2D, float scale, float size, BlendMode blendMode, const Vector3& constraintAxis, bool isSoftParticle, RenderView& view, SpriteRenderType renderType)
	{
		auto rot = Matrix::CreateFromYawPitchRoll(constraintAxis.y, constraintAxis.x, constraintAxis.z);
		auto half = size * scale * scale * 0.5f;
		auto right = Vector3::Transform(Vector3(half, 0.0f, 0.0f), rot);
		auto up = Vector3::Transform(Vector3(0.0f, half, 0.0f), rot);

		AddQuad(sprite, pos - right + up, pos + right + up, pos + right - up, pos - right - up, color, orient2D, scale, Vector2(size, size), blendMode, true, view);
	}

	// Untextured quad with one color; forwards to the per-corner color version.
	void Renderer::AddColoredQuad(const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Vector3& vertex3,
		const Vector4& color, BlendMode blendMode, RenderView& view)
	{
		AddColoredQuad(vertex0, vertex1, vertex2, vertex3, color, color, color, color, blendMode, view, SpriteRenderType::Default);
	}

	// Untextured quad with per-corner colors, drawn with the white sprite.
	void Renderer::AddColoredQuad(const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Vector3& vertex3,
		const Vector4& color0, const Vector4& color1, const Vector4& color2, const Vector4& color3,
		BlendMode blendMode, RenderView& view, SpriteRenderType renderType)
	{
		auto sprite = RendererSpriteToDraw{};

		sprite.Type = SpriteType::ThreeD;
		sprite.Sprite = &_whiteSprite;
		sprite.vtx1 = vertex0;
		sprite.vtx2 = vertex1;
		sprite.vtx3 = vertex2;
		sprite.vtx4 = vertex3;
		sprite.c1 = color0;
		sprite.c2 = color1;
		sprite.c3 = color2;
		sprite.c4 = color3;
		sprite.BlendMode = blendMode;
		sprite.pos = (vertex0 + vertex1 + vertex2 + vertex3) / 4.0f;
		sprite.SoftParticle = false;
		sprite.renderType = renderType;

		view.SpritesToDraw.push_back(sprite);
	}

	// Blend modes the scene renderer draws in batches; sprites with other blend modes are sorted with the transparent faces.
	static bool IsBatchedSpriteBlendMode(BlendMode blendMode)
	{
		return (blendMode == BlendMode::Opaque || blendMode == BlendMode::Additive ||
				blendMode == BlendMode::Distortion || blendMode == BlendMode::AlphaTest);
	}

	// Adds the sprites with sorted blend modes to the sorted faces and orders the others for batching. Only the indices of
	// the batched sprites are sorted, by sprite, blend mode and state, so sprite records never move; it is not a depth
	// sort. Depth sorting of blended sprites is done later together with the other transparent faces.
	void Renderer::SortAndPrepareSprites(RenderView& view)
	{
		view.BatchedSprites.clear();

		for (int i = 0; i < (int)view.SpritesToDraw.size(); i++)
		{
			auto& sprite = view.SpritesToDraw[i];
			if (IsBatchedSpriteBlendMode(sprite.BlendMode))
			{
				view.BatchedSprites.push_back(i);
				continue;
			}

			// Distance to the camera is the key of the sprite in the transparent sort; for quads pos is the corner average.
			int distance = (int)(sprite.pos - view.Camera.WorldPosition).Length();

			auto object = RendererSortableObject{};
			object.ObjectType = RendererObjectType::Sprite;
			object.Sprite = &sprite;

			CollectSortedSprite(view, object, distance);
		}

		const auto* sprites = view.SpritesToDraw.data();
		std::sort(
			view.BatchedSprites.begin(), view.BatchedSprites.end(),
			[sprites](int index0, int index1)
			{
				const auto& sprite0 = sprites[index0];
				const auto& sprite1 = sprites[index1];

				if (sprite0.Sprite != sprite1.Sprite)
					return (sprite0.Sprite > sprite1.Sprite);

				if (sprite0.BlendMode != sprite1.BlendMode)
					return (sprite0.BlendMode > sprite1.BlendMode);

				if (sprite0.SoftParticle != sprite1.SoftParticle)
					return sprite0.SoftParticle;

				if (sprite0.renderType != sprite1.renderType)
					return (sprite0.renderType < sprite1.renderType);

				return (index0 < index1);
			});
	}
}
