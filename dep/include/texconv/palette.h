#pragma once

#include <texconv/common.h>

class ImageContainer;

class Palette {
public:
	Palette() = default;
	Palette(const ImageContainer& images);

	int colorCount() const { return (int)colorsVec.size(); }
	void clear() { colorsMap.clear(); colorsVec.clear(); }

	void insert(uint32_t argb);

	int indexOf(uint32_t argb) const;
	uint32_t colorAt(int index) const;

	bool load(const limen::stl::string& filename);
	bool save(const limen::stl::string& filename) const;
	limen::stl::vector<uint8_t> encode() const;
private:
	limen::stl::unordered_map<uint32_t,int> colorsMap;
	limen::stl::vector<uint32_t> colorsVec;
};