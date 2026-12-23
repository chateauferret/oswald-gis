#pragma once

#include <glad/gl.h>

#include <vector>

class FileDialogTextures {
public:
    FileDialogTextures();
    ~FileDialogTextures();
    FileDialogTextures(const FileDialogTextures&) = delete;
    FileDialogTextures& operator=(const FileDialogTextures&) = delete;

    void Flush();

private:
    std::vector<GLuint> pendingDeletions_;
};
