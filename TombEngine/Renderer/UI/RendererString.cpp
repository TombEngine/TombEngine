#include "framework.h"
#include "Renderer/Renderer.h"

#include "Renderer/Backend/SceneRenderer.h"

#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Specific/clock.h"
#include "Specific/trutils.h"

using namespace TEN::Utils;

// Text of the 2D layer: strings are laid out in display space (wrapped, aligned, scaled to the screen) when added,
// and resolved into Backend::OverlayText entries for the scene renderer when the layer is recorded.

namespace TEN::Renderer
{
	// Debug string, shown only in debug mode on its debug page.
	void Renderer::AddDebugString(const std::string& string, const Vector2& pos, const Color& color, float scale, RendererDebugPage page)
	{
		constexpr auto FLAGS = (int)PrintStringFlags::Outline | (int)PrintStringFlags::Center;

		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		AddString(string, pos, color, scale, FLAGS);
	}

	// Shorter forms of the full AddString below: the first uses the system text scale, as menus do; omitted areas
	// disable wrapping and an omitted previous position disables interpolation.
	void Renderer::AddString(int x, int y, const std::string& string, unsigned int color, int flags)
	{
		AddString(string, Vector2(x, y), Color(color), std::max(0.1f, g_GameFlow->GetSettings()->UI.SystemTextScale), flags);
	}

	void Renderer::AddString(const std::string& string, const Vector2& pos, const Color& color, float scale, int flags)
	{
		AddString(string, pos, Vector2::Zero, Color(color), scale, flags);
	}

	void Renderer::AddString(const std::string& string, const Vector2& pos, const Vector2& area, const Color& color, float scale, int flags)
	{
		AddString(string, pos, pos, area, color, scale, flags);
	}

	// Splits a string into lines (wrapped to the area width when given) and queues them with their screen position,
	// previous position for interpolation, scale and alignment flags.
	void Renderer::AddString(const std::string& string, const Vector2& pos, const Vector2& prevPos, const Vector2& area, const Color& color, float scale, int flags)
	{
		if (_isLocked)
			return;

		if (string.empty())
			return;

		try
		{
			auto screenRes = GetScreenResolution();
			auto factor = Vector2(screenRes.x / DISPLAY_SPACE_RES.x, screenRes.y / DISPLAY_SPACE_RES.y);
			float uiScale = (screenRes.x > screenRes.y) ? factor.y : factor.x;
			float fontSpacing = _gameFont.LineSpacing;
			float fontScale = REFERENCE_FONT_SIZE / fontSpacing;
			float stringScale = (uiScale * fontScale) * scale;
			float spaceWidth = _gameFont.MeasureString(" ").x * stringScale;

			std::vector<std::string> stringLines;

			if (area.x > 0.0f)
			{
				// Split the string into native lines first.
				auto inputLines = SplitString(string);

				for (const auto& inputLine : inputLines)
				{
					if (inputLine.empty())
					{
						// Preserve empty lines.
						stringLines.push_back("");
						continue;
					}

					auto words = SplitWords(inputLine);
					std::string currentLine;
					float currentLineWidth = 0.0f;

					for (const auto& word : words)
					{
						float wordWidth = _gameFont.MeasureString(word).x * stringScale;

						if (!currentLine.empty() && (currentLineWidth + wordWidth + spaceWidth > area.x * factor.x))
						{
							stringLines.push_back(currentLine);
							currentLine.clear();
							currentLineWidth = 0.0f;
						}

						if (!currentLine.empty())
						{
							currentLine += " ";
							currentLineWidth += spaceWidth;
						}

						currentLine += word;
						currentLineWidth += wordWidth;
					}

					if (!currentLine.empty())
						stringLines.push_back(currentLine);
				}
			}
			else
			{
				stringLines = SplitString(string);
			}

			// Calculate total height for vertical centering.
			float totalHeight = 0.0f;
			for (const auto& line : stringLines)
			{
				if (line.empty())
					totalHeight += fontSpacing * stringScale;
				else
					totalHeight += _gameFont.MeasureString(line).y * stringScale;
			}

			// Calculate maximum textbox height.
			float maxHeight = (area.y > 0.0f) ? area.y * factor.y : 0.0f;
			if (maxHeight > 0.0f && totalHeight > maxHeight)
				totalHeight = maxHeight;

			// Compute vertical offset based on alignment flags.
			float yBase = pos.y * factor.y;
			float yBasePrev = prevPos.y * factor.y;

			if (flags & (int)PrintStringFlags::VerticalBottom)
			{
				yBase -= totalHeight;
				yBasePrev -= totalHeight;
			}
			else if (flags & (int)PrintStringFlags::VerticalCenter)
			{
				yBase -= totalHeight / 2.0f;
				yBasePrev -= totalHeight / 2.0f;
			}

			float yOffset = 0.0f;
			for (const auto& line : stringLines)
			{
				// Prepare structure for renderer.
				RendererStringToDraw rString;
				rString.String = line;
				rString.Flags = flags;
				rString.Position = Vector2::Zero;
				rString.Color = color;
				rString.Scale = stringScale;

				// Measure string.
				auto stringSize = line.empty() ? Vector2(0.0f, fontSpacing * rString.Scale) : _gameFont.MeasureString(line) * rString.Scale;

				// If height clipping enabled, stop drawing when exceeding maxHeight.
				if (maxHeight > 0.0f && (yOffset + stringSize.y) > maxHeight)
					break;

				// X position.
				if (flags & (int)PrintStringFlags::Center)
				{
					rString.Position.x = (pos.x * factor.x) - (stringSize.x / 2.0f);
					rString.PrevPosition.x = (prevPos.x * factor.x) - (stringSize.x / 2.0f);
				}
				else if (flags & (int)PrintStringFlags::Right)
				{
					rString.Position.x = (pos.x * factor.x) - stringSize.x;
					rString.PrevPosition.x = (prevPos.x * factor.x) - stringSize.x;
				}
				else
				{
					// Calculate indentation to account for string scaling.
					auto indent = line.empty() ? 0.0f : _gameFont.FindGlyph((unsigned char)line.at(0))->XAdvance * rString.Scale;

					rString.Position.x = pos.x * factor.x + indent;
					rString.PrevPosition.x = prevPos.x * factor.x + indent;
				}

				// Y position.
				rString.Position.y = yBase + yOffset;
				rString.PrevPosition.y = yBasePrev + yOffset;

				// Blink the string, if flag is set.
				if (flags & (int)PrintStringFlags::Blink)
					rString.Color *= _blinkColorValue;

				// Advance vertical offset and add current substring.
				yOffset += stringSize.y;
				_stringsToDraw.push_back(rString);
			}
		}
		catch (std::exception& ex)
		{
			TENLog(std::string("Unable to process string: '") + string + "'. Exception: " + std::string(ex.what()), LogLevel::Error);
		}
	}

	// Strings: interpolated position, outline shadow first, premultiplied faded color.
	void Renderer::GetResolvedStrings(std::vector<Backend::OverlayText>& texts)
	{
		float shadowOffset = 1.5f / (REFERENCE_FONT_SIZE / _gameFont.LineSpacing);
		auto shadowColor = (Vector4)g_GameFlow->GetSettings()->UI.ShadowTextColor;

		for (const auto& rString : _stringsToDraw)
		{
			auto drawPos = Vector2::Lerp(rString.PrevPosition, rString.Position, g_FrameClock.GetInterpolationFactor(true));
			if (rString.Flags & (int)PrintStringFlags::Outline)
			{
				texts.push_back(Backend::OverlayText{ rString.String, drawPos + Vector2(shadowOffset * rString.Scale),
					(shadowColor * rString.Color.w * shadowColor.w) * ScreenFadeCurrent, rString.Scale });
			}

			texts.push_back(Backend::OverlayText{ rString.String, drawPos, (rString.Color * rString.Color.w) * ScreenFadeCurrent, rString.Scale });
		}
	}

	// Adds the queued strings to the 2D layer as text entries.
	void Renderer::DrawAllStrings()
	{
		if (_stringsToDraw.empty())
			return;

		int firstText = (int)_uiFrame.Texts.size();
		GetResolvedStrings(_uiFrame.Texts);
		for (int i = firstText; i < (int)_uiFrame.Texts.size(); i++)
			AddUiLayer(Backend::OverlayLayerType::Texts, i);
	}
}
