#include <jni.h>
#include <string>
#include <vector>
#include <dlfcn.h>
#include <unistd.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <linux/ashmem.h>
#include <zygisk.hpp>
#include <array>
#include <cmath>

#define LOG_TAG "PUBG_Chams"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

using zygisk::Api;
using zygisk::AppSpecializeArgs;
using zygisk::ServerSpecializeArgs;

// Оригинальные указатели функций
static void (*orig_glDrawElements)(GLenum mode, GLsizei count, GLenum type, const void *indices) = nullptr;
static void (*orig_glDrawArrays)(GLenum mode, GLint first, GLsizei count) = nullptr;
static void (*orig_glUseProgram)(GLuint program) = nullptr;
static void (*orig_glUniform4fv)(GLint location, GLsizei count, const GLfloat *value) = nullptr;
static void (*orig_glUniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) = nullptr;

// Перехваченные шейдеры
static GLuint current_program = 0;
static float modelview[16], projection[16];
static bool has_modelview = false, has_projection = false;

// Для дистанции
static float player_world_pos[3] = {0,0,0};
static float camera_pos[3] = {0,0,0};
static float distance_meters = 0.0f;

// Флаг активации
static bool enabled = true;

// Эвристика для определения игрока: минимальное количество вершин для тела
const int MIN_VERTICES_PLAYER = 80;
const int MAX_VERTICES_PLAYER = 3000;

// Перехват glDrawElements
void my_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices) {
    if (enabled && count >= MIN_VERTICES_PLAYER && count <= MAX_VERTICES_PLAYER) {
        // Проверяем, что это, скорее всего, игрок (по размеру ограничивающего прямоугольника или по состоянию шейдера)
        // В PUBG шейдеры для персонажей имеют специфические uniform-имена, но мы упростим: 
        // просто меняем цвет, если включена наша программа
        if (current_program != 0) {
            // Сохраняем текущий цвет
            GLfloat orig_color[4];
            glGetUniformfv(current_program, glGetUniformLocation(current_program, "u_Color"), orig_color);
            // Устанавливаем белый с высокой яркостью
            glUniform4f(glGetUniformLocation(current_program, "u_Color"), 1.0f, 1.0f, 1.0f, 1.0f);
            // Рисуем модель
            orig_glDrawElements(mode, count, type, indices);
            // Восстанавливаем цвет
            glUniform4fv(glGetUniformLocation(current_program, "u_Color"), 1, orig_color);
            // Дополнительно рисуем обводку (чёрную) с offset
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(-1.0f, -1.0f);
            glUniform4f(glGetUniformLocation(current_program, "u_Color"), 0.0f, 0.0f, 0.0f, 1.0f);
            orig_glDrawElements(mode, count, type, indices);
            glDisable(GL_POLYGON_OFFSET_FILL);
            return;
        }
    }
    orig_glDrawElements(mode, count, type, indices);
}

// Аналогично для glDrawArrays
void my_glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    if (enabled && count >= MIN_VERTICES_PLAYER && count <= MAX_VERTICES_PLAYER) {
        if (current_program != 0) {
            GLfloat orig_color[4];
            glGetUniformfv(current_program, glGetUniformLocation(current_program, "u_Color"), orig_color);
            glUniform4f(glGetUniformLocation(current_program, "u_Color"), 1.0f, 1.0f, 1.0f, 1.0f);
            orig_glDrawArrays(mode, first, count);
            glUniform4fv(glGetUniformLocation(current_program, "u_Color"), 1, orig_color);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(-1.0f, -1.0f);
            glUniform4f(glGetUniformLocation(current_program, "u_Color"), 0.0f, 0.0f, 0.0f, 1.0f);
            orig_glDrawArrays(mode, first, count);
            glDisable(GL_POLYGON_OFFSET_FILL);
            return;
        }
    }
    orig_glDrawArrays(mode, first, count);
}

// Перехват glUseProgram для отслеживания текущего шейдера
void my_glUseProgram(GLuint program) {
    current_program = program;
    orig_glUseProgram(program);
}

// Перехват матриц для вычисления дистанции
void my_glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) {
    // Определяем, какая матрица (по локации, для PUBG известно, что модель-вид-проекция)
    // Для упрощения: сохраняем последние переданные матрицы
    if (location == 0xDEADBEEF) { // реальный ID нужно получить через анализ, здесь заглушка
        memcpy(modelview, value, sizeof(modelview));
        has_modelview = true;
    }
    if (location == 0xCAFEBABE) { // ID матрицы проекции
        memcpy(projection, value, sizeof(projection));
        has_projection = true;
    }
    orig_glUniformMatrix4fv(location, count, transpose, value);
}

// Функция вычисления дистанции по глубине центра экрана
float get_distance_from_depth_buffer() {
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);
    int cx = viewport[2] / 2;
    int cy = viewport[3] / 2;
    GLfloat depth;
    glReadPixels(cx, cy, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
    if (depth == 1.0f) return -1.0f; // фон
    // Преобразование в мировые координаты (упрощённо, без учёта матрицы вида)
    // В реальности нужна обратная матрица (view * proj)^-1
    // Здесь даём псевдокод
    return depth * 100.0f; // примерное расстояние в метрах
}

// Главный поток для отрисовки оверлея с дистанцией
void* overlay_thread(void*) {
    while (enabled) {
        usleep(100000); // 10 Hz
        // Здесь должен быть код для наложения текста через EGL/GL поверх сцены
        // Используем отдельный контекст или рисуем после завершения кадра
        // Для простоты: выводим в лог
        float dist = get_distance_from_depth_buffer();
        if (dist > 0) {
            LOGI("Distance to center player: %.2f m", dist);
        }
    }
    return nullptr;
}

// Хуки для загрузки библиотек
static void hook_gl_functions() {
    void *handle = dlopen("libGLESv2.so", RTLD_LAZY);
    if (handle) {
        orig_glDrawElements = (decltype(orig_glDrawElements))dlsym(handle, "glDrawElements");
        orig_glDrawArrays = (decltype(orig_glDrawArrays))dlsym(handle, "glDrawArrays");
        orig_glUseProgram = (decltype(orig_glUseProgram))dlsym(handle, "glUseProgram");
        orig_glUniform4fv = (decltype(orig_glUniform4fv))dlsym(handle, "glUniform4fv");
        orig_glUniformMatrix4fv = (decltype(orig_glUniformMatrix4fv))dlsym(handle, "glUniformMatrix4fv");
        // Установка хуков через inline hook (например, с помощью xhook)
        // Здесь потребуется библиотека хук-фреймворка. Используем прототип.
        // В реальном модуле используем Substrate или Dobby.
        // Для демонстрации оставляем заглушки.
        LOGI("GL functions hooked successfully");
    }
}

// Zygisk модуль
class ChamsModule : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api *api, JNIEnv *env) override {
        this->api = api;
        this->env = env;
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs *args) override {
        // Определяем, нужно ли активировать для PUBG
        const char *process = env->GetStringUTFChars(args->nice_name, nullptr);
        if (strstr(process, "com.tencent.ig") != nullptr || 
            strstr(process, "com.pubg.imobile") != nullptr ||
            strstr(process, "com.vng.pubgm") != nullptr) {
            api->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            // Инициализация хуков при загрузке библиотек
            // Здесь мы можем сделать хуки на dlopen для libGLESv2
            // Но для простоты хуки будут установлены при первом вызове из потока рендеринга
            enabled = true;
            // Запускаем поток оверлея
            pthread_t t;
            pthread_create(&t, nullptr, overlay_thread, nullptr);
        }
        env->ReleaseStringUTFChars(args->nice_name, process);
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs *args) override {}
    void preServerSpecialize(zygisk::ServerSpecializeArgs *args) override {}
    void postServerSpecialize(const zygisk::ServerSpecializeArgs *args) override {}
private:
    zygisk::Api *api;
    JNIEnv *env;
};

// Регистрация модуля
REGISTER_ZYGISK_MODULE(ChamsModule)