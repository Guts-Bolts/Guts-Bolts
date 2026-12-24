export default {
  id: 'fresh-toolbox', name: 'Fresh Toolbox', version: '0.8.3', time: 1798001969, tag: 'Fix',
  summary: 'The Windows build and installer use the newer MSYS2 toolkit, so they keep working.',
  items: [
    'MSYS2 (the free compiler kit Windows uses to build Guts & Bolts) is retiring its old MINGW64 packages, and the graphics library GLFW has already gone missing there',
    'The Windows installer, the Windows build check and the trusted Windows build now use the UCRT64 packages instead',
    'The build setup tool is updated to version 2.35.0',
  ],
};
