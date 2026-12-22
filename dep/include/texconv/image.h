#pragma once

#include <texconv/common.h>

class Image {
public:
	Image();
	Image(int width, int height, const limen::stl::vector<RGBA>& = {} );

	bool loadFromBuffer(const limen::stl::vector<RGBA>& buffer, int width, int height);
	bool loadFromFile(const limen::stl::string& path);
	bool saveToFile(const limen::stl::string& path) const;

	int width() const;
	int height() const;
	const limen::stl::vector<RGBA>& pixels() const;

	RGBA pixel(int x,int y) const;

	void setPixel(int x,int y, RGBA pixel);

	Image scaled(int newW,int newH,bool nearest) const;

	void allocateIndexed(int colors);
	void setIndexedPixel(int x,int y, uint8_t index);
	uint8_t indexedPixelAt(int x,int y) const;

	bool isIndexed() const { return indexedMode; }

private:
	int w, h;
	bool indexedMode;
	limen::stl::vector<RGBA> p;
	limen::stl::vector<uint8_t> indexed;
};