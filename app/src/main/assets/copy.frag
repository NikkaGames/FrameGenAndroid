#extension GL_OES_EGL_image_external : require
precision highp float;
varying vec2 uv;
uniform mat4 xform;
uniform samplerExternalOES source;

void main() {
    gl_FragColor = texture2D(source, (xform * vec4(uv, 0.0, 1.0)).xy);
}
