#include "../../include/NavKit/render/Shader.h"

#include <fstream>
#include <glm/glm.hpp>
#include <GL/glew.h>

#include "../../include/NavKit/module/Logger.h"

Shader::Shader() : ID(0) {}

void Shader::loadShaders(const char* vertexPath, const char* fragmentPath) {
    std::string vertexCode;
    std::string fragmentCode;
    std::ifstream vShaderFile;
    std::ifstream fShaderFile;
    vShaderFile.exceptions(std::ifstream::failbit | std::ifstream::badbit);
    fShaderFile.exceptions(std::ifstream::failbit | std::ifstream::badbit);
    try {
        vShaderFile.open(vertexPath);
        fShaderFile.open(fragmentPath);
        std::stringstream vShaderStream, fShaderStream;
        vShaderStream << vShaderFile.rdbuf();
        fShaderStream << fShaderFile.rdbuf();
        vShaderFile.close();
        fShaderFile.close();
        vertexCode = vShaderStream.str();
        fragmentCode = fShaderStream.str();
    } catch (std::ifstream::failure _) {
        Logger::log(NK_ERROR, "Failed to read shader files");
    }
    const char* vShaderCode = vertexCode.c_str();
    const char* fShaderCode = fragmentCode.c_str();
    unsigned int vertex, fragment;
    int success;
    char infoLog[512];

    vertex = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertex, 1, &vShaderCode, nullptr);
    glCompileShader(vertex);
    glGetShaderiv(vertex, GL_COMPILE_STATUS, &success);
    if (!success) {
        glGetShaderInfoLog(vertex, 512, nullptr, infoLog);
        Logger::log(NK_ERROR, "Failed to load vertex shader: %s", infoLog);
    };

    fragment = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fragment, 1, &fShaderCode, nullptr);
    glCompileShader(fragment);
    glGetShaderiv(fragment, GL_COMPILE_STATUS, &success);
    if (!success) {
        glGetShaderInfoLog(fragment, 512, nullptr, infoLog);
        Logger::log(NK_ERROR, "Failed to load fragment shader: %s", infoLog);
    }

    ID = glCreateProgram();
    glAttachShader(ID, vertex);
    glAttachShader(ID, fragment);
    glLinkProgram(ID);
    glGetProgramiv(ID, GL_LINK_STATUS, &success);
    if (!success) {
        glGetProgramInfoLog(ID, 512, nullptr, infoLog);
        Logger::log(NK_ERROR, "Failed to link program: %s", infoLog);
    }

    glDeleteShader(vertex);
    glDeleteShader(fragment);
}

void Shader::use() const {
    glUseProgram(ID);
}

void Shader::setBool(const std::string& name, const bool value) const {
    glUniform1i(glGetUniformLocation(ID, name.c_str()), static_cast<int>(value));
}

void Shader::setInt(const std::string& name, const int value) const {
    glUniform1i(glGetUniformLocation(ID, name.c_str()), value);
}

void Shader::setFloat(const std::string& name, const float value) const {
    glUniform1f(glGetUniformLocation(ID, name.c_str()), value);
}

void Shader::setVec3(const std::string& name, const glm::vec3& value) const {
    glUniform3fv(glGetUniformLocation(ID, name.c_str()), 1, &value[0]);
}

void Shader::setVec4(const std::string& name, const glm::vec4& value) const {
    glUniform4fv(glGetUniformLocation(ID, name.c_str()), 1, &value[0]);
}

void Shader::setVec3Array(const std::string& name, const std::vector<glm::vec3>& values) const {
    if (!values.empty()) {
        glUniform3fv(glGetUniformLocation(ID, name.c_str()), static_cast<GLsizei>(values.size()), &values[0][0]);
    }
}

void Shader::setFloatArray(const std::string& name, const std::vector<float>& values) const {
    if (!values.empty()) {
        glUniform1fv(glGetUniformLocation(ID, name.c_str()), static_cast<GLsizei>(values.size()), values.data());
    }
}

void Shader::setIntArray(const std::string& name, const std::vector<int>& values) const {
    if (!values.empty()) {
        glUniform1iv(glGetUniformLocation(ID, name.c_str()), static_cast<GLsizei>(values.size()), values.data());
    }
}

void Shader::setMat3(const std::string& name, const glm::mat3& mat) const {
    glUniformMatrix3fv(glGetUniformLocation(ID, name.c_str()), 1, GL_FALSE, &mat[0][0]);
}

void Shader::setMat4Array(const std::string& name, const std::vector<glm::mat4>& values) const {
    if (!values.empty()) {
        glUniformMatrix4fv(
            glGetUniformLocation(ID, name.c_str()), static_cast<GLsizei>(values.size()), GL_FALSE, &values[0][0][0]);
    }
}

void Shader::setMat4(const std::string& name, const glm::mat4& mat) const {
    glUniformMatrix4fv(glGetUniformLocation(ID, name.c_str()), 1, GL_FALSE, &mat[0][0]);
}
