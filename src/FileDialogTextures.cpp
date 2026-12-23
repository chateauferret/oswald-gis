#include "FileDialogTextures.hpp"

#include <ImFileDialog.h>

#include <cstdint>
#include <stdexcept>
#include <string>

FileDialogTextures::FileDialogTextures() {
    auto& picker = ifd::FileDialog::Instance();
    picker.CreateTexture = [](std::uint8_t* pixels, int width, int height, char format) -> void* {
        GLuint texture = 0;
        glCreateTextures(GL_TEXTURE_2D, 1, &texture);
        glTextureStorage2D(texture, 1, GL_RGBA8, width, height);
        glTextureSubImage2D(texture, 0, 0, 0, width, height,
                            format == 0 ? GL_BGRA : GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        glTextureParameteri(texture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(texture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(texture, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(texture, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (const auto error = glGetError(); error != GL_NO_ERROR) {
            glDeleteTextures(1, &texture);
            throw std::runtime_error("Cannot upload file dialog texture: OpenGL error " +
                                     std::to_string(error));
        }
        return reinterpret_cast<void*>(static_cast<std::uintptr_t>(texture));
    };
    picker.DeleteTexture = [this](void* handle) {
        // ImGui draw commands may still reference textures released by the picker this frame.
        const auto texture = static_cast<GLuint>(reinterpret_cast<std::uintptr_t>(handle));
        if (texture != 0) pendingDeletions_.push_back(texture);
    };
}

FileDialogTextures::~FileDialogTextures() {
    auto& picker = ifd::FileDialog::Instance();
    picker.Close();
    Flush();
    picker.CreateTexture = {};
    picker.DeleteTexture = {};
}

void FileDialogTextures::Flush() {
    for (const auto texture : pendingDeletions_) glDeleteTextures(1, &texture);
    pendingDeletions_.clear();
}
