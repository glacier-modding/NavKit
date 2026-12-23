#pragma once

#include <string>
#include <sstream>
#include <vector>
#include <glm/fwd.hpp>

class Shader {
public:
    unsigned int ID;

    Shader();

    void loadShaders(const char* vertexPath, const char* fragmentPath);

    void use() const;

    void setBool(const std::string& name, bool value) const;

    void setInt(const std::string& name, int value) const;

    void setFloat(const std::string& name, float value) const;

    void setVec3(const std::string& name, const glm::vec3& value) const;

    void setVec4(const std::string& name, const glm::vec4& value) const;

    void setVec3Array(const std::string& name, const std::vector<glm::vec3>& values) const;

    void setFloatArray(const std::string& name, const std::vector<float>& values) const;

    void setIntArray(const std::string& name, const std::vector<int>& values) const;

    void setMat3(const std::string& name, const glm::mat3& mat) const;

    void setMat4Array(const std::string& name, const std::vector<glm::mat4>& values) const;

    void setMat4(const std::string& name, const glm::mat4& mat) const;
};
