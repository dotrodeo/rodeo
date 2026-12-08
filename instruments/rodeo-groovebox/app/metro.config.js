// Metro, plus the shared host protocol client in rodeo-sdk/host-js, which the
// app takes by file: path (it ships TypeScript source, no build step)
const path = require('path');
const { getDefaultConfig } = require('expo/metro-config');

const config = getDefaultConfig(__dirname);
config.watchFolders = [path.resolve(__dirname, '../../../rodeo-sdk/host-js')];
config.resolver.nodeModulesPaths = [path.resolve(__dirname, 'node_modules')];
module.exports = config;
