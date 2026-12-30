#pragma once

namespace TEN::Utils
{
	// Memory utilities

	float ToMegabytes(unsigned long long bytes);
	
	// String utilities

	std::string ConstructAssetDirectory(std::string customDirectory);
	std::string ReplaceNewLineSymbols(const std::string& string);

	std::string  ToUpper(std::string string);
	std::string  ToLower(std::string string);
	std::string  ToString(const std::wstring& wString);
	std::string  ToString(const wchar_t* wString);
	std::wstring ToWString(const std::string& string);
	std::wstring ToWString(const char* cString);
	std::string  Trim(std::string string);
	bool         StartsWith(const std::string& string, const char* pref);
	int          ToInt(const std::string& string, int fallback);
	float        ToFloat(const std::string& string, float fallback);
	bool         ToBool(const std::string& string, bool fallback);

	std::vector<std::string> SplitString(const std::string& string);
	std::vector<std::string> SplitWords(const std::string& input);

	int GetHash(const std::string& string);
	constexpr int GetHash(const char* str)
	{
		if (str == nullptr || str[0] == '\0')
			return 0;

		unsigned int hash = 2166136261u;
		for (; *str != '\0'; ++str)
		{
			hash ^= static_cast<unsigned char>(*str);
			hash *= 16777619u;
		}

		return static_cast<int>(hash);
	}

	// 2D space utilities
	std::optional<Vector2> Get2DPosition(const Vector3& pos);
	Vector2 GetAspectCorrect2DPosition(const Vector2& pos);
	Vector2 Convert2DPositionToNDC(const Vector2& pos);
	Vector2 ConvertNDCTo2DPosition(const Vector2& ndc);

	// Templates

	// True if the function object stores the given plain function.
	template <typename TReturn, typename... TArgs>
	bool IsFunction(const std::function<TReturn(TArgs...)>& function, TReturn(*target)(TArgs...))
	{
		auto* storedTarget = function.template target<TReturn(*)(TArgs...)>();
		return (storedTarget != nullptr && *storedTarget == target);
	}

	template <typename TElement>
	bool Contains(const std::vector<TElement>& vector, const TElement& element)
	{
		auto it = std::find(vector.begin(), vector.end(), element);
		return (it != vector.end());
	}

	template <typename TContainer, typename TElement>
	bool Contains(const TContainer& cont, const TElement& element)
	{
		auto it = std::find(cont.begin(), cont.end(), element);
		return (it != cont.end());

	}

	template <typename TElement>
	void Erase(std::vector<TElement>& vector, unsigned int elementId)
	{
		vector.erase(vector.begin() + elementId);
	}

	template <typename TElement>
	void PushUnique(std::vector<TElement>& vector, const TElement& element)
	{
		if (!Contains(vector, element))
			vector.push_back(element);
	}

	template <typename TElement>
	std::vector<TElement> RemoveDuplicates(const std::vector<TElement>& vector)
	{
		auto uniqueElements = std::unordered_set<T>{};
		auto newVector = std::vector<T>{};

		for (const auto& element : vector)
		{
			if (uniqueElements.find(element) == uniqueElements.end())
			{
				uniqueElements.insert(element);
				newVector.push_back(element);
			}
		}

		return newVector;
	}

	template <typename TElement>
	void Remove(std::vector<TElement>& vector, const TElement& element)
	{
		auto it = std::remove(vector.begin(), vector.end(), element);
		vector.erase(it, vector.end());
	}

	// Miscellanea utilities
	#define SAFE_DELETE(x) if (x != nullptr) x.reset();
	#define ARGB_TO_UINT(a,r,g,b) \
		((D3DCOLOR)((((unsigned int)(a) & 0xFF) << 24) | \
					(((unsigned int)(r) & 0xFF) << 16) | \
					(((unsigned int)(g) & 0xFF) <<  8) | \
					(((unsigned int)(b) & 0xFF))))
}
