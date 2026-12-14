#include "framework.h"

#include "Renderer/Renderer.h"
#include "Renderer/RendererEnums.h"
#include "Specific/configuration.h"
#include "Specific/trutils.h"

using TEN::Renderer::g_Renderer;

namespace TEN::Utils
{
	// UTF-8 conversion that does not depend on the C locale. wchar_t holds UTF-16 on Windows and UTF-32 elsewhere;
	// invalid sequences become the replacement character, as with the Windows API.

	constexpr auto REPLACEMENT_CHARACTER = 0xFFFDu;

	static bool IsSurrogate(unsigned int codePoint)
	{
		return (codePoint >= 0xD800 && codePoint <= 0xDFFF);
	}

	static void AppendUtf8(std::string& string, unsigned int codePoint)
	{
		if (codePoint > 0x10FFFF || IsSurrogate(codePoint))
			codePoint = REPLACEMENT_CHARACTER;

		if (codePoint < 0x80)
		{
			string += (char)codePoint;
		}
		else if (codePoint < 0x800)
		{
			string += (char)(0xC0 | (codePoint >> 6));
			string += (char)(0x80 | (codePoint & 0x3F));
		}
		else if (codePoint < 0x10000)
		{
			string += (char)(0xE0 | (codePoint >> 12));
			string += (char)(0x80 | ((codePoint >> 6) & 0x3F));
			string += (char)(0x80 | (codePoint & 0x3F));
		}
		else
		{
			string += (char)(0xF0 | (codePoint >> 18));
			string += (char)(0x80 | ((codePoint >> 12) & 0x3F));
			string += (char)(0x80 | ((codePoint >> 6) & 0x3F));
			string += (char)(0x80 | (codePoint & 0x3F));
		}
	}

	static void AppendWide(std::wstring& wString, unsigned int codePoint)
	{
		if (sizeof(wchar_t) == 2 && codePoint >= 0x10000)
		{
			codePoint -= 0x10000;
			wString += (wchar_t)(0xD800 + (codePoint >> 10));
			wString += (wchar_t)(0xDC00 + (codePoint & 0x3FF));
			return;
		}

		wString += (wchar_t)codePoint;
	}

	// Decodes the code point at the index and moves the index past it.
	static unsigned int DecodeUtf8(const std::string& string, int& index)
	{
		auto lead = (unsigned char)string[index++];
		if (lead < 0x80)
			return lead;

		int continuationCount = 0;
		unsigned int codePoint = 0;
		unsigned int minCodePoint = 0;

		if ((lead & 0xE0) == 0xC0)
		{
			continuationCount = 1;
			codePoint = lead & 0x1F;
			minCodePoint = 0x80;
		}
		else if ((lead & 0xF0) == 0xE0)
		{
			continuationCount = 2;
			codePoint = lead & 0x0F;
			minCodePoint = 0x800;
		}
		else if ((lead & 0xF8) == 0xF0)
		{
			continuationCount = 3;
			codePoint = lead & 0x07;
			minCodePoint = 0x10000;
		}
		else
		{
			return REPLACEMENT_CHARACTER;
		}

		for (int i = 0; i < continuationCount; i++)
		{
			if (index >= (int)string.size() || ((unsigned char)string[index] & 0xC0) != 0x80)
				return REPLACEMENT_CHARACTER;

			codePoint = (codePoint << 6) | ((unsigned char)string[index++] & 0x3F);
		}

		// Overlong encodings, surrogates and values past Unicode are invalid.
		if (codePoint < minCodePoint || codePoint > 0x10FFFF || IsSurrogate(codePoint))
			return REPLACEMENT_CHARACTER;

		return codePoint;
	}

	float ToMegabytes(unsigned long long bytes)
	{
		return (float)bytes / (1024.0f * 1024.0f);
	}

	std::string ConstructAssetDirectory(std::string customDirectory)
	{
		static const int searchDepth = 2;
		static const std::string upDir = "../";
		static const std::string testPath = "Scripts/Gameflow.lua";

		if (!customDirectory.empty())
		{
			// Replace all backslashes with forward slashes.
			std::replace(customDirectory.begin(), customDirectory.end(), '\\', '/');

			// Add trailing slash if missing.
			if (customDirectory.back() != '/')
				customDirectory += '/';
		}

		// Wrap directory depth searching into try-catch block to avoid crashes if we get too
		// shallow directory level (e.g. if user have placed executable in a disk root folder).

		try
		{
			// First, search custom directory, if exists, only then try own (empty) subdirectory.

			for (int useCustomSubdirectory = 1; useCustomSubdirectory >= 0; useCustomSubdirectory--)
			{
				// Quickly exit if no custom directory specified.

				if (useCustomSubdirectory && customDirectory.empty())
					continue;

				for (int depth = 0; depth < searchDepth + 1; depth++)
				{
					auto result = useCustomSubdirectory ? customDirectory : std::string{};
					bool isAbsolute = useCustomSubdirectory && std::filesystem::path(result).is_absolute();

					if (isAbsolute)
					{
						// Custom directory may be specified as absolute. In such case, it makes no sense
						// to search for assets on extra depth levels, since user never would expect that.

						if (depth > 0)
							break;
					}
					else
					{
						// Add upward directory levels, according to current depth.

						for (int level = 0; level < depth; level++)
							result = upDir + result;
					}

					// Look if provided test path / file exists in current folder. If it is,
					// it means this is a valid asset folder.

					auto testDir = result + (useCustomSubdirectory ? "/" : "") + testPath;
					if (std::filesystem::is_regular_file(testDir))
						return result;
				}
			}
		}
		catch (std::exception ex)
		{
			// Use .EXE path if any error is encountered.
			return std::string{};
		}

		// Use .EXE path if no any assets were found.
		return std::string{};
	}

	std::string ToUpper(std::string string)
	{
		std::transform(string.begin(), string.end(), string.begin(), [](unsigned char c) { return std::toupper(c); });
		return string;
	}
	
	std::string ToLower(std::string string)
	{
		std::transform(string.begin(), string.end(), string.begin(), [](unsigned char c) { return std::tolower(c); });
		return string;
	}

	std::string Trim(std::string string)
	{
		auto isNotSpace = [](unsigned char ch)
		{
			return !std::isspace(ch);
		};

		auto left = std::find_if(string.begin(), string.end(), isNotSpace);
		string.erase(string.begin(), left);

		auto right = std::find_if(string.rbegin(), string.rend(), isNotSpace).base();
		string.erase(right, string.end());

		return string;
	}

	bool StartsWith(const std::string& string, const char* pref)
	{
		return string.rfind(pref, 0) == 0;
	}

	int ToInt(const std::string& string, int fallback)
	{
		try
		{
			return std::stoi(string);
		}
		catch (...)
		{
			return fallback;
		}
	}

	float ToFloat(const std::string& string, float fallback)
	{
		try
		{
			return std::stof(string);
		}
		catch (...)
		{
			return fallback;
		}
	}

	bool ToBool(const std::string& string, bool fallback)
	{
		if (string == "1" || string == "true" || string == "True" || string == "TRUE")
			return true;

		if (string == "0" || string == "false" || string == "False" || string == "FALSE")
			return false;

		return fallback;
	}

	std::string ToString(const std::wstring& wString)
	{
		return ToString(wString.c_str());
	}

	// Thread-safe conversion to local calendar time; the C library spells it differently on Windows.
	std::tm GetLocalTime(std::time_t time)
	{
		auto result = std::tm{};

#ifdef SDL_PLATFORM_WIN32
		localtime_s(&result, &time);
#else
		localtime_r(&time, &result);
#endif

		return result;
	}

	std::string ToString(const wchar_t* wString)
	{
		if (wString == nullptr)
			return {};

		auto result = std::string();
		for (int i = 0; wString[i] != L'\0'; i++)
		{
			auto codePoint = (unsigned int)wString[i];

			// UTF-16 surrogate pair, which only occurs where wchar_t is 16-bit.
			auto nextUnit = (unsigned int)wString[i + 1];
			if (codePoint >= 0xD800 && codePoint <= 0xDBFF && nextUnit >= 0xDC00 && nextUnit <= 0xDFFF)
			{
				codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (nextUnit - 0xDC00);
				i++;
			}

			AppendUtf8(result, codePoint);
		}

		return result;
	}

	std::wstring ToWString(const std::string& string)
	{
		auto result = std::wstring();
		result.reserve(string.size());

		int index = 0;
		while (index < (int)string.size())
			AppendWide(result, DecodeUtf8(string, index));

		return result;
	}

	std::wstring ToWString(const char* cString)
	{
		if (!cString || !*cString)
			return {};

		return ToWString(std::string(cString));
	}

	std::string ReplaceNewLineSymbols(const std::string& string)
	{
		auto result = string;
		std::string::size_type index = 0;

		while ((index = result.find("\\n", index)) != std::string::npos) 
		{
			result.replace(index, 2, "\n");
			++index;
		}

		return result;
	}

	std::vector<std::string> SplitString(const std::string& string)
	{
		auto strings = std::vector<std::string>{};

		// Exit early if string is single line.
		if (string.find('\n') == std::string::npos)
		{
			strings.push_back(string);
			return strings;
		}

		std::string::size_type pos = 0;
		std::string::size_type prev = 0;
		while ((pos = string.find('\n', prev)) != std::string::npos)
		{
			strings.push_back(string.substr(prev, pos - prev));
			prev = pos + 1;
		}

		strings.push_back(string.substr(prev));
		return strings;
	}

	std::vector<std::string> SplitWords(const std::string& input)
	{
		std::vector<std::string> words;
		std::stringstream stream(input);
		std::string word;

		while (stream >> word)
			words.push_back(word);

		return words;
	}

	int GetHash(const std::string& string)
	{
		return GetHash(string.c_str());
	}

    Vector2 GetAspectCorrect2DPosition(const Vector2& pos)
    {
        auto screenRes = GetConfiguredScreenResolution().ToVector2();
        float screenResAspect = screenRes.x / screenRes.y;
        float aspectDelta = screenResAspect - DISPLAY_SPACE_ASPECT;

		auto correctedPos = pos;
        if (aspectDelta > EPSILON)
        {
			correctedPos.x *= 1.0f - (aspectDelta / 2);
        }
        else if (aspectDelta < -EPSILON)
        {
			correctedPos.y *= 1.0f - (aspectDelta / 2);
        }

        return correctedPos;
    }

    Vector2 Convert2DPositionToNDC(const Vector2& pos)
    {
        return Vector2(
            ((pos.x * 2) / DISPLAY_SPACE_RES.x) - 1.0f,
            1.0f - ((pos.y * 2) / DISPLAY_SPACE_RES.y));
    }

    Vector2 ConvertNDCTo2DPosition(const Vector2& ndc)
    {
        return Vector2(
            ((ndc.x + 1.0f) * DISPLAY_SPACE_RES.x) / 2,
            ((1.0f - ndc.y) * DISPLAY_SPACE_RES.y) / 2);
    }

}
