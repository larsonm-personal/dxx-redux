#ifdef _MSC_VER
// The native engine leaves packed legacy structures active at include sites
#pragma pack(push, 1)
#endif
#include "../oof.h"
#include "../oof_mesh.h"
#ifdef _MSC_VER
struct PackingRestored {
	char byte;
	int integer;
};
static_assert(sizeof(PackingRestored) == 5, "OOF headers must restore the caller packing");
#pragma pack(pop)
#endif
static_assert(offsetof(xl_compat::OofRenderFace, triangles) == 24, "OOF mesh layout must not depend on legacy header order");
#include "../oof_geometry.h"
#include "../model_geometry.h"
#include <fstream>
#include <iostream>
#include <iterator>

using Bytes = std::vector<uint8_t>;
static void check(bool value, const char *message)
{
	if (!value) throw std::runtime_error(message);
}
#include "oof_fixture.h"
#include "oof_metadata_controls.h"
using namespace xl_oof_test;
static bool rejected(const Bytes &bytes)
{
	try {
		(void) xl_compat::read_oof(bytes);
		return false;
	} catch (const std::runtime_error &) {
		return true;
	}
}
static void subcall_angles()
{
	// Two OP_DEFPOINTS clouds and a translated child, with one header root
	Bytes bytes(80);
	for (const int start : { 0, 50 }) {
		bytes[start] = 1;
		bytes[start + 2] = 2;
		for (int axis = 0; axis < 3; ++axis)
			bytes[start + 16 + axis * 4] = 64;
	}
	bytes[28] = 6; // OP_SUBCALL
	bytes[30] = 9;
	bytes[32] = 128;
	bytes[44] = 22; // The child starts after the parent's OP_EOF
	const xl_compat::ModelGeometry geometry(bytes.data(), bytes.size(), 1);
	const auto boxes = geometry.hitbox_bounds();
	check(boxes.size() == 3 && boxes[2].offset[0] == 128 && boxes[0].high[0] == 192,
	      "POF angle slot changed child traversal or translated bounds");
	const auto radius = geometry.custom_radius();
	bytes[30] = 0;
	check(radius > 0 && xl_compat::ModelGeometry(bytes.data(), bytes.size(), 1).custom_radius() == radius,
	      "POF radius depends on animation slot");
	const auto invalid = [&](unsigned count) {
		try {
			(void) xl_compat::ModelGeometry(bytes.data(), bytes.size(), count);
			return false;
		} catch (const std::runtime_error &) {
			return true;
		}
	};
	check(invalid(0) && invalid(11), "Invalid POF model count accepted");
	bytes[30] = 10;
	check(invalid(1) && invalid(10), "Out-of-range POF animation slot accepted");
	bytes[30] = bytes[31] = 255;
	check(invalid(1), "Negative POF animation slot accepted");
	bytes[30] = bytes[31] = 0;
	bytes[44] = 0;
	check(invalid(1), "Recursive POF child accepted");
	bytes[44] = 52;
	check(invalid(1), "Missing POF child accepted");
	// Every child uses slot zero. The independent hitbox bound must still hold.
	bytes.assign(10 * 22 + 2, 0);
	for (int index = 0; index < 10; ++index) {
		bytes[index * 22] = 6;
		bytes[index * 22 + 16] = 22;
	}
	check(invalid(1), "Too many POF hitboxes accepted through a shared angle slot");
}

int main(int argc, char **argv)
{
	try {
		subcall_angles();
		metadata_controls();
		const auto bytes = fixture();
		const auto model = xl_compat::read_oof(bytes);
		const auto &part = model.submodels.at(0);
		check(model.textures.at(0) == "owned-skin" && part.offset == xl_compat::OofVector{ 2, 3, 4 } &&
		          part.properties == "$facing" && part.alpha.at(1) == 0.5f && part.faces.at(0).corners.at(2).v == 1,
		      "OOF decoder lost authored geometry/material data");
		for (std::size_t size = 0; size < bytes.size(); ++size)
			check(rejected(Bytes(bytes.begin(), bytes.begin() + size)), "Truncated OOF was accepted");
		{
			constexpr unsigned length_offset = 12;
			const auto texture_bytes = uint32_t(8 + model.textures.at(0).size());
			const auto header_offset = length_offset + 4 + texture_bytes;
			auto overstated = bytes;
			patch32(overstated, length_offset, texture_bytes + 52);
			const auto decoded = xl_compat::read_oof(overstated);
			check(decoded.textures == model.textures && decoded.submodels.at(0).vertices == part.vertices,
			      "OOF texture length moved the decoded model boundary");
			for (std::size_t size = 0; size < overstated.size(); ++size)
				check(rejected(Bytes(overstated.begin(), overstated.begin() + size)), "Truncated OOF with overstated texture length was accepted");
			overstated.at(header_offset) = 'X';
			check(rejected(overstated), "OOF texture length recovered outside the model header boundary");
			auto understated = bytes;
			patch32(understated, length_offset, texture_bytes - 1);
			check(rejected(understated), "OOF texture read passed the declared length");
		}
		check(rejected(fixture(-2)) && rejected(fixture(1)) && rejected(fixture(-1, 3)) && rejected(fixture(-1, 2, 1)), "Invalid OOF references accepted");
		{
			// Two distinct submodels pointing at each other remain invalid
			const auto cyclic_part = fixture(1, 2, 0, "", 1, 1);
			Bytes cyclic(cyclic_part.begin(), cyclic_part.begin() + 8);
			xl_compat::oof_detail::Reader records(cyclic_part.data() + 8, cyclic_part.size() - 8);
			while (records.remaining()) {
				const std::string tag(reinterpret_cast<const char *>(records.take(4)), 4);
				const auto size = records.count(1024 * 1024);
				const auto *data = records.take(size);
				Bytes payload(data, data + size);
				if (tag == "OHDR") patch32(payload, 0, 2);
				chunk(cyclic, tag.c_str(), payload);
				if (tag == "SOBJ") {
					patch32(payload, 0, 1);
					patch32(payload, 4, 0);
					chunk(cyclic, tag.c_str(), payload);
				}
			}
			check(rejected(cyclic), "Cyclic OOF parents accepted");
		}
		auto static_model = model;
		static_model.submodels.at(0).properties.clear();
		const auto mesh = xl_compat::compile_oof_mesh(static_model, true);
		check(mesh.low == xl_compat::OofVector{ 2, 3, 4 } && mesh.high == xl_compat::OofVector{ 3, 4, 4 } &&
		          mesh.faces.at(0).triangles.at(1).color[3] == 0.5f && mesh.faces.at(0).triangles.at(2).uv[1] == -1,
		      "OOF mesh lost transformed bounds, alpha or UV direction");
		const auto geometry = xl_compat::oof_native_geometry(mesh);
		const auto bounds = xl_compat::ModelGeometry(geometry.data(), geometry.size(), 1).hitbox_bounds();
		check(bounds[0].low == std::array<int32_t, 3>{ 2 * 65536, 3 * 65536, 4 * 65536 } &&
		          bounds[0].high == std::array<int32_t, 3>{ 3 * 65536, 4 * 65536, 4 * 65536 },
		      "Native OOF geometry lost authored bounds");
		{
			xl_compat::OofMesh large;
			for (int i = 0; i < 400; ++i) {
				auto face = mesh.faces.at(0);
				for (auto &vertex : face.triangles) vertex.position[0] += float(i * 2);
				large.faces.push_back(std::move(face));
			}
			const auto payload = xl_compat::oof_native_geometry(large);
			const auto word = [&](std::size_t at) { return unsigned(payload.at(at)) | unsigned(payload.at(at + 1)) << 8; };
			const auto integer_at = [&](std::size_t at) { return int32_t(word(at) | uint32_t(word(at + 2)) << 16); };
			std::vector<std::array<int32_t, 3>> bank;
			unsigned banks = 0, triangles = 0;
			std::size_t at = 0;
			while (word(at)) {
				if (word(at) == 1) {
					bank.resize(word(at + 2));
					check(!bank.empty() && bank.size() <= 1000, "Native geometry batch exceeds scratch bank");
					at += 4;
					for (auto &point : bank)
						for (auto &axis : point) {
							axis = integer_at(at);
							at += 4;
						}
					++banks;
				} else {
					check(word(at) == 2 && word(at + 2) == 3, "Unexpected native geometry opcode");
					for (unsigned corner = 0; corner < 3; ++corner)
						for (unsigned axis = 0; axis < 3; ++axis)
							check(bank.at(word(at + 30 + corner * 2))[axis] == int32_t(large.faces.at(triangles).triangles.at(corner).position[axis] * 65536),
							      "Native geometry batching changed authored triangle vertices");
					++triangles;
					at += 36;
				}
			}
			check(banks > 1 && triangles == large.faces.size() && at + 2 == payload.size(), "Native geometry batching lost faces or termination");
			check(xl_compat::ModelGeometry(payload.data(), payload.size(), 1).custom_radius() > 0, "Batched geometry has no native radius");
		}
		auto extended = bytes;
		chunk(extended, "ATCH", Bytes{ 1, 2, 3 });
		check(xl_compat::read_oof(extended).additional_chunks.at(0).bytes == Bytes({ 1, 2, 3 }), "OOF extension silently discarded");
		for (int i = 1; i < argc; ++i) {
			std::ifstream file(argv[i], std::ios::binary);
			check(bool(file), "Cannot open original OOF");
			const auto original = xl_compat::read_oof(Bytes(std::istreambuf_iterator<char>(file), {}));
			const auto original_mesh = xl_compat::compile_oof_mesh(original, false);
			check(!original_mesh.faces.empty(), "Original OOF has no compiled faces");
			const auto payload = xl_compat::oof_native_geometry(original_mesh);
			check(xl_compat::ModelGeometry(payload.data(), payload.size(), 1).custom_radius() > 0, "Original OOF has no native collision radius");
			std::cout << argv[i] << ": " << original.submodels.size() << " submodels, " << original.textures.size() << " textures\n";
			for (const auto &entry : original.submodels) std::cout << "  " << entry.first << " parent=" << entry.second.parent << " properties=" << entry.second.properties << '\n';
		}
		std::cout << "OOF decoder controls passed\n";
		return 0;
	} catch (const std::exception &error) {
		std::cerr << error.what() << '\n';
		return 1;
	}
}
