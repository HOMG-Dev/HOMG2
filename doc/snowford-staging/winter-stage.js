"use strict";

const WinterStage = (() => {
  const add = (first, second) => first.map((value, index) => value + second[index]);
  const diff = (first, second) => first.map((value, index) => value - second[index]);
  const scale = (vector, factor) => vector.map(value => value * factor);
  const unit = vector => scale(vector, 1 / Math.max(0.00001, Math.hypot(...vector)));
  const dot = (first, second) => first.reduce((total, value, index) => total + value * second[index], 0);
  const cross = (first, second) => [
    first[1] * second[2] - first[2] * second[1],
    first[2] * second[0] - first[0] * second[2],
    first[0] * second[1] - first[1] * second[0]
  ];
  const up = [0, 1, 0];
  const shadow = [0.56, 0.65, 0.72];
  const colors = new Map();
  function tint(color, strength = 1) {
    if (!colors.has(color)) {
      colors.set(color, [16, 8, 0].map(shift => ((color >> shift) & 255) / 255));
    }
    return scale(colors.get(color), strength);
  }

  class Model {
    constructor() {
      this.data = [];
      this.casts = false;
    }
    face(points, color, light = 1) {
      const rgb = tint(color, light);
      for (let index = 2; index < points.length; index++) {
        const vertices = [points[0], points[index - 1], points[index]];
        for (const point of vertices) this.data.push(...point, ...rgb);
        if (this.casts) {
          for (const [east, height, north] of vertices) {
            this.data.push(east + height * 0.76, 0.016, north + height * 0.38, ...shadow);
          }
        }
      }
    }
    box(centre, size, color, axes = [[1, 0, 0], up, [0, 0, 1]]) {
      const halves = axes.map((axis, index) => scale(axis, size[index] / 2));
      for (let index = 0; index < 3; index++) {
        const next = halves[(index + 1) % 3], last = halves[(index + 2) % 3];
        for (const sign of [-1, 1]) {
          const base = add(centre, scale(halves[index], sign));
          const normal = scale(axes[index], sign);
          const shade = 0.79 + 0.33 * Math.max(0, dot(normal, [-0.46, 0.8, -0.38])) + normal[1] * 0.045;
          this.face([add(add(base, next), last), add(diff(base, next), last),
                     diff(diff(base, next), last), diff(add(base, next), last)], color, shade);
        }
      }
    }
    bar(start, end, width, color, depth = width) {
      const axis = unit(diff(end, start));
      const side = unit(cross(axis, Math.abs(axis[1]) > 0.95 ? [0, 0, 1] : up));
      this.box(scale(add(start, end), 0.5), [width, Math.hypot(...diff(end, start)), depth],
               color, [side, axis, cross(side, axis)]);
    }
    tier(east, height, north, radius, top, length, color, sides = 7) {
      const rim = (index, scaleBy, rise) => [
        east + scaleBy * Math.sin(2 * Math.PI * index / sides), height + rise,
        north + scaleBy * Math.cos(2 * Math.PI * index / sides)
      ];
      for (let index = 0; index < sides; index++) {
        const first = rim(index, radius, 0), second = rim(index + 1, radius, 0);
        const third = rim(index + 1, top, length), fourth = rim(index, top, length);
        this.face([first, second, third, fourth], color, 0.89 + 0.14 * Math.cos(2 * Math.PI * index / sides + 2.1));
        if (top) this.face([third, fourth, [east, height + length, north]], color, 1.03);
      }
    }
    pine(east, north, height) {
      this.box([east, height * 0.34, north], [0.18, height * 0.68, 0.18], 0x4e504d);
      for (let level = 0; level < 3; level++) {
        const radius = height * (0.22 - level * 0.036), base = height * (0.19 + level * 0.19);
        this.tier(east, base, north, radius, 0, height * 0.43, 0x314c4c);
        this.tier(east, base + height * 0.066, north, radius * 0.91, 0, height * 0.39, 0xc6d4d6);
      }
    }
    house(east, north, width, height, paint) {
      const half = width * 0.5, depth = 5.4;
      this.box([east, height * 0.5, north + depth * 0.5], [width, height, depth], paint);
      for (const side of [north, north + depth]) {
        this.face([[east - half, height, side], [east, height + 2.1, side], [east + half, height, side]], paint, 0.86);
      }
      for (const sign of [-1, 1]) {
        this.face([[east, height + 2.14, north - 0.46], [east + sign * (half + 0.44), height - 0.12, north - 0.46],
                   [east + sign * (half + 0.44), height - 0.12, north + depth + 0.46], [east, height + 2.14, north + depth + 0.46]],
                  0xe5e9e7, sign === 1 ? 0.87 : 1);
        this.bar([east, height + 2.07, north - 0.45], [east + sign * (half + 0.4), height - 0.18, north - 0.45], 0.16, 0x535452);
        const offset = east + sign * width * 0.247;
        this.box([offset, 1.77, north - 0.035], [1.24, 1.58, 0.1], 0xe0dacf);
        this.box([offset, 1.77, north - 0.096], [1, 1.32, 0.04], 0x30434b);
        this.box([offset, 1.77, north - 0.13], [0.07, 1.36, 0.05], 0xc3bfb3);
        this.box([offset, 1.89, north - 0.13], [1, 0.07, 0.05], 0xc3bfb3);
        this.box([offset, 1, north - 0.19], [1.45, 0.1, 0.39], 0xecf1ee);
        this.box([east + sign * (half - 0.07), height / 2, north - 0.034], [0.14, height, 0.1], 0xbcb7ab);
      }
      this.box([east + half * 0.6, height + 1.4, north + 2.5], [0.7, 2.5, 0.66], 0x825449);
      this.box([east + half * 0.6, height + 2.69, north + 2.5], [0.85, 0.14, 0.77], 0xf1f4ef);
      this.box([east, 0.2, north - 0.04], [width, 0.4, 0.12], 0x687276);
    }
    fence(left, right, north, height = 1.15) {
      const count = Math.ceil((right - left) / 0.38);
      const step = (right - left) / count;
      for (let index = 0; index < count; index++) {
        const centre = left + step * (index + 0.5);
        const top = height + Math.sin(index * 1.533) * 0.025;
        this.box([centre, top / 2, north], [step * 0.94, top, 0.14], [0x947866, 0x927668, 0x876a57][index % 3]);
      }
      this.box([(left + right) / 2, height + 0.015, north], [right - left, 0.075, 0.21], 0xecf1ef);
      for (const edge of [left, right]) {
        this.box([edge, height * 0.54, north], [0.2, height * 1.08, 0.24], 0x574b43);
        this.box([edge, height * 1.08, north], [0.23, 0.06, 0.27], 0xdde2df);
      }
    }
    town() {
      this.face([[-170, 0, -170], [170, 0, -170], [170, 0, 170], [-170, 0, 170]], 0xd2dee2);
      for (let index = 0; index < 32; index++) {
        const angle = index * 2.399;
        this.tier(Math.cos(angle) * 71, -3.3, Math.sin(angle) * 71, 26, 0.6,
                  12 + 11 * Math.cos(index * 41) ** 2, index % 2 ? 0x9baeba : 0xd4dcdb);
      }
      for (let index = 0; index < 63; index++) {
        const angle = index * 2.399, distance = 27 + 12 * Math.sin(index * 15) ** 2;
        this.pine(Math.cos(angle) * distance, Math.sin(angle) * distance, 4 + 8 * Math.cos(index * 27) ** 2);
      }
      this.casts = true;
      const paints = [0xa2523c, 0x638083, 0xc4b299, 0x69726d];
      for (let index = 0; index < 5; index++) {
        this.house(-22 + index * 10.7, 15.4 + 2.1 * Math.sin(index * 4.7), 6.8 + index % 2, 3.45 + 0.4 * (index % 3), paints[index % 4]);
      }
      for (const [east, north, height] of [[-14, 6, 8], [-13, 9, 6], [7, 13, 8], [14, 9, 8], [17, 7, 5], [-17, -3, 6], [18, -4, 8]]) {
        this.pine(east, north, height);
      }
      const poles = [-18, -5.3, 9.1, 20];
      for (const [index, east] of poles.entries()) {
        this.box([east, 3, 9.3], [0.15, 6, 0.15], 0x65584e);
        this.box([east, 5.64, 9.3], [1.35, 0.11, 0.12], 0x554c44);
        if (!index) continue;
        for (const shift of [-0.54, 0.54]) {
          const sag = fraction => [poles[index - 1] + (east - poles[index - 1]) * fraction + shift,
                                  5.71 - 0.66 * Math.sin(Math.PI * fraction), 9.3 + shift];
          for (let part = 0; part < 8; part++) this.bar(sag(part / 8), sag((part + 1) / 8), 0.025, 0x4f514d);
        }
      }
      this.fence(-19, -6.8, 7.7);
      this.fence(5.6, 18, 7.4);
      this.casts = false;
      for (const level of [-2, -1.78, 1.68, 1.9]) {
        this.face([[-35, 0.007, level], [35, 0.007, level], [35, 0.007, level + 0.11], [-35, 0.007, level + 0.11]], 0xbdcdd3);
      }
      for (let index = 0; index < 165; index++) {
        const east = 18 * Math.sin(index * 73.24), north = 8 * Math.sin(index * 16.73) + 2;
        this.face([[east, 0.009, north], [east + 0.12, 0.009, north - 0.08], [east + 0.22, 0.009, north + 0.04]], 0xadc3cc);
      }
      this.casts = true;
    }
    person({east, north, heading, red = false, step = 0, duck = 0, reload = 0, carry = false, band = false, flash = false}) {
      const ahead = [Math.cos(heading), 0, Math.sin(heading)];
      const lateral = [-ahead[2], 0, ahead[0]];
      const frame = [lateral, up, ahead];
      const place = (side, height, forward) => add([east, height, north], add(scale(ahead, forward), scale(lateral, side)));
      const coat = red ? 0xb44332 : 0x25587d;
      const light = red ? 0xce5038 : 0x3375a0;
      const dark = red ? 0x64382d : 0x233f54;
      const drop = duck * 0.54;
      for (const side of [-1, 1]) {
        const swing = step * side * 0.33;
        const hip = place(0.105 * side, 0.86 - drop, -0.07 * duck);
        const knee = place(0.146 * side, 0.44 - 0.17 * duck, 0.12 + 0.37 * duck + swing * 0.7);
        const foot = place(0.165 * side, 0.14, swing - 0.12 * side - 0.04 * duck);
        this.bar(hip, knee, 0.18, dark, 0.21);
        this.bar(knee, foot, 0.15, coat, 0.16);
        this.box(add(foot, scale(ahead, 0.045)), [0.18, 0.245, 0.325], 0x292f32, frame);
      }
      this.box(place(0, 1.096 - drop, 0), [0.463, 0.61, 0.325], coat, frame);
      this.box(place(0, 0.88 - drop, 0), [0.48, 0.09, 0.36], 0x383e39, frame);
      this.box(place(0, 1.16 - drop, -0.236), [0.397, 0.49, 0.195], 0x595f4d, frame);
      this.box(place(0, 1.23 - drop, -0.34), [0.38, 0.05, 0.03], 0x353d36, frame);
      this.box(place(0, 1.425 - drop, 0.05), [0.305, 0.14, 0.283], dark, frame);
      this.box(place(0, 1.536 - drop, 0.083), [0.225, 0.219, 0.21], 0xc58f72, frame);
      this.box(place(0, 1.567 - drop, 0.195), [0.239, 0.065, 0.047], 0x292f32, frame);
      const head = place(0, 1.605 - drop, 0.066);
      this.tier(...head, 0.192, 0.126, 0.139, light, 10);
      this.tier(...head, 0.21, 0.21, 0.031, dark, 10);
      if (band) this.tier(head[0], head[1] + 0.043, head[2], 0.19, 0.166, 0.055, 0xf0e6cc, 10);
      const stock = place(-0.09, (carry ? 1.26 : 1.375) - drop, 0.115);
      const muzzle = carry ? place(0.17, 0.74 - drop, 0.87) : place(-0.085, 1.4 - drop + reload * 0.56, 1.1 - reload * 0.46);
      const gun = fraction => add(stock, scale(diff(muzzle, stock), fraction));
      this.bar(stock, gun(0.69), 0.084, 0x212a2d, 0.11);
      this.bar(gun(0.48), muzzle, 0.044, 0x303738);
      this.box(add(gun(0.37), [0, -0.112, 0]), [0.068, 0.178, 0.106], 0x30383b, frame);
      for (const side of [-1, 1]) {
        const shoulder = place(0.235 * side, 1.31 - drop, 0.01);
        const elbow = place(0.297 * side, 1.09 - drop, side < 0 ? 0.115 : 0.26);
        const hand = side < 0 ? gun(0.24) : add(gun(0.56 - 0.19 * reload), [0, -0.38 * reload, 0]);
        this.bar(shoulder, elbow, 0.169, light);
        this.bar(elbow, hand, 0.132, coat);
        this.box(hand, [0.125, 0.13, 0.145], 0x30393a, frame);
      }
      if (flash) {
        this.bar(muzzle, add(muzzle, scale(ahead, 0.33)), 0.132, 0xffb132);
        this.tier(...add(muzzle, [0, -0.125, 0]), 0.06, 0.109, 0.24, 0xffe5a7);
      }
    }
  }

  const sky = [0.73, 0.814, 0.852];
  function create(canvas) {
    const context = canvas.getContext("webgl", {alpha: false, antialias: true, preserveDrawingBuffer: true});
    if (!context) return null;
    const program = context.createProgram();
    function compile(type, source) {
      const shader = context.createShader(type);
      context.shaderSource(shader, source);
      context.compileShader(shader);
      if (!context.getShaderParameter(shader, context.COMPILE_STATUS)) throw Error(context.getShaderInfoLog(shader));
      context.attachShader(program, shader);
    }
    compile(context.VERTEX_SHADER, `
      attribute vec3 point;
      attribute vec3 paint;
      uniform vec3 eye, forward, rightward, upward;
      uniform vec2 zoom;
      varying vec3 color;
      varying float depth;
      void main() {
        vec3 offset = point-eye;
        depth = dot(offset,forward);
        gl_Position = vec4(zoom * vec2(dot(offset,rightward), dot(offset,upward)), 1.0008*depth-0.16, depth);
        color = paint;
      }`);
    compile(context.FRAGMENT_SHADER, `
      precision mediump float;
      varying vec3 color;
      varying float depth;
      void main() {
        float density=1.0-exp(-0.018*max(0.0,depth-3.0));
        gl_FragColor=vec4(mix(color,vec3(0.73,0.814,0.852),density),1.0);
      }`);
    context.linkProgram(program);
    if (!context.getProgramParameter(program, context.LINK_STATUS)) throw Error(context.getProgramInfoLog(program));
    context.useProgram(program);
    context.enable(context.DEPTH_TEST);
    context.clearColor(...sky, 1);
    const fixed = context.createBuffer(), moving = context.createBuffer();
    const positions = context.getAttribLocation(program, "point");
    const colors = context.getAttribLocation(program, "paint");
    context.enableVertexAttribArray(positions);
    context.enableVertexAttribArray(colors);
    const uniforms = Object.fromEntries(["eye", "forward", "rightward", "upward", "zoom"].map(key =>
      [key, context.getUniformLocation(program, key)]));
    let fixedCount = 0;
    function draw(buffer, count) {
      context.bindBuffer(context.ARRAY_BUFFER, buffer);
      context.vertexAttribPointer(positions, 3, context.FLOAT, false, 24, 0);
      context.vertexAttribPointer(colors, 3, context.FLOAT, false, 24, 12);
      context.drawArrays(context.TRIANGLES, 0, count);
    }
    return {
      prepare(model) {
        fixedCount = model.data.length / 6;
        context.bindBuffer(context.ARRAY_BUFFER, fixed);
        context.bufferData(context.ARRAY_BUFFER, new Float32Array(model.data), context.STATIC_DRAW);
      },
      render(model, view) {
        const forward = unit(diff(view.aim, view.eye));
        const rightward = unit(cross(up, forward));
        const zoom = 1 / Math.tan(view.fov * Math.PI / 360);
        context.viewport(0, 0, canvas.width, canvas.height);
        context.clear(context.COLOR_BUFFER_BIT | context.DEPTH_BUFFER_BIT);
        context.uniform3fv(uniforms.eye, view.eye);
        context.uniform3fv(uniforms.forward, forward);
        context.uniform3fv(uniforms.rightward, rightward);
        context.uniform3fv(uniforms.upward, cross(forward, rightward));
        context.uniform2f(uniforms.zoom, zoom, zoom * canvas.width / canvas.height);
        draw(fixed, fixedCount);
        context.bindBuffer(context.ARRAY_BUFFER, moving);
        context.bufferData(context.ARRAY_BUFFER, new Float32Array(model.data), context.DYNAMIC_DRAW);
        draw(moving, model.data.length / 6);
      }
    };
  }
  return {Model, create};
})();
