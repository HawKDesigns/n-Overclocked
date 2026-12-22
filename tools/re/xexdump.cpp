#include "xex_image.h"
#include <cstdio>
#include <fstream>
#include <vector>
#include <iterator>
int main(int argc, char** argv) {
  std::ifstream f(argv[1], std::ios::binary);
  std::vector<rex::u8> file((std::istreambuf_iterator<char>(f)), {});
  auto img = rex::filesystem::XEXImage::Parse(file);
  if (!img) { std::puts("parse failed"); return 1; }
  std::vector<rex::u8> image(img->GetImageSize());
  auto r = img->Decode(file, image);
  if (!r) { std::puts("decode failed"); return 1; }
  std::ofstream o(argv[2], std::ios::binary);
  o.write((const char*)image.data(), image.size());
  std::printf("image size 0x%zx\n", image.size());
}
