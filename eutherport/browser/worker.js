// Dark Messiah EutherPort Browser Build Worker (translate / compile / link)
importScripts('/build/shared.js', '/build/fself.js', '/build/translator.js');

async function fetchGunzip(url) {
    const resp = await fetch(url);
    if (!resp.ok) throw new Error('HTTP ' + resp.status + ' for ' + url);
    const ds = new DecompressionStream('gzip');
    const buf = await new Response(resp.body.pipeThrough(ds)).arrayBuffer();
    return new Uint8Array(buf);
}

function untar(bytes) {
    const files = {};
    let off = 0;
    const dec = new TextDecoder();
    while (off + 512 <= bytes.length) {
        const hdr = bytes.subarray(off, off + 512);
        if (hdr.every(b => b === 0)) break;
        const name = dec.decode(hdr.subarray(0, 100)).replace(/\0.*$/, '');
        const sizeStr = dec.decode(hdr.subarray(124, 136)).replace(/\0.*$/, '').trim();
        const size = parseInt(sizeStr || '0', 8);
        const type = hdr[156];
        off += 512;
        if (type === 0 || type === 48) {
            files[name] = bytes.slice(off, off + size);
        }
        off += Math.ceil(size / 512) * 512;
    }
    return files;
}

importScripts('/build/hash.js');
let cachedMemfsMod = null;
let cachedClangMod = null;
let cachedHeaders = null;

async function ensureCompiler(msg) {
    if (msg.memfsMod) cachedMemfsMod = msg.memfsMod;
    if (msg.clangMod) cachedClangMod = msg.clangMod;
    if (msg.headers) cachedHeaders = msg.headers;
    if (!cachedMemfsMod) cachedMemfsMod = await WebAssembly.compile(await fetchGunzip(msg.baseUrl + '/build/memfs.gz'));
    if (!cachedClangMod) cachedClangMod = await WebAssembly.compile(await fetchGunzip(msg.baseUrl + '/build/clang.gz'));
    if (!cachedHeaders) cachedHeaders = untar(await fetchGunzip(msg.baseUrl + '/build/headers.tar.gz'));
}

function makeApi(wasmMap, stderrOut) {
    return new API({
        readBuffer: async name => {
            if (name === 'sysroot.tar') return new ArrayBuffer(0);
            throw new Error('Unexpected readBuffer: ' + name);
        },
        compileStreaming: async name => {
            if (wasmMap[name]) return wasmMap[name];
            throw new Error('Unexpected compileStreaming: ' + name);
        },
        hostWrite: s => { if (stderrOut) stderrOut.push(s); },
    });
}

function populateFiles(memfs, fileMap) {
    const dirs = new Set();
    for (const [vpath, bytes] of Object.entries(fileMap)) {
        const parts = vpath.split('/');
        for (let i = 1; i < parts.length; i++) {
            const d = parts.slice(0, i).join('/');
            if (!dirs.has(d)) { memfs.addDirectory(d); dirs.add(d); }
        }
        memfs.addFile(vpath, bytes);
    }
}

self.onmessage = async (ev) => {
    const msg = ev.data;
    try {
        if (msg.type === 'shader-python') {
            const [py, helpers] = await Promise.all([
                fetchGunzip(msg.baseUrl + '/build/python.wasm.gz'),
                fetchGunzip(msg.baseUrl + '/build/shader-tools.tar.gz'),
            ]);
            const files = Object.assign(untar(helpers), msg.files);
            files['task.json'] = new TextEncoder().encode(JSON.stringify(msg.task));
            const out = await GradiusTranslator.translateElf(new Uint8Array(), files,
                await WebAssembly.compile(py), line => {
                    if (line.startsWith('@darkmessiah ')) self.postMessage({type:'progress',detail:JSON.parse(line.slice(13))});
                });
            self.postMessage({ok:true,out});
            return;
        }
        if (msg.type === 'shader-tool') {
            const names = {glslang:['glslang','createGlslang'],dedup:['spirv-opt','createSpirvTools'],gcn:['psbc','createPsbc']};
            const [name,factoryName] = names[msg.phase];
            importScripts('/build/' + name + '.js');
            const module = await WebAssembly.compile(await fetchGunzip(msg.baseUrl + '/build/' + name + '.wasm.gz'));
            const out = {};
            for (let i=0;i<msg.metadata.length;i++) {
                const item=msg.metadata[i], inputExt=msg.phase==='glslang'?'.glsl':'.spv', outputExt=msg.phase==='gcn'?'.gcn':'.spv';
                const bytes=msg.files[item.name+inputExt];
                if(msg.phase==='dedup'&&!item.dedup){
                    out[item.name+outputExt]=bytes;
                    if((i+1)%10===0||i+1===msg.metadata.length)self.postMessage({type:'progress',detail:['shader-'+msg.phase,i+1,msg.metadata.length]});
                    continue;
                }
                const logs=[];
                const m=await self[factoryName]({noInitialRun:true,print:s=>logs.push(s),printErr:s=>logs.push(s),
                    instantiateWasm(imports,receive){const instance=new WebAssembly.Instance(module,imports);receive(instance,module);return instance.exports;}});
                m.FS.writeFile('/input',bytes);
                const args=msg.phase==='glslang'?['-V','-S',item.pixel?'frag':'vert','-o','/output','/input']:
                    msg.phase==='dedup'?['--skip-validation','--remove-duplicates','-o','/output','/input']:['/input','/output',item.pixel?'1':'0'];
                try {
                    const code=m.callMain(args);if(code)throw Error('exit '+code);
                    out[item.name+outputExt]=m.FS.readFile('/output');
                } catch(e) {throw Error(item.name+': '+e+' '+logs.slice(-6).join('\n'));}
                if((i+1)%10===0||i+1===msg.metadata.length)self.postMessage({type:'progress',detail:['shader-'+msg.phase,i+1,msg.metadata.length]});
            }
            self.postMessage({ok:true,out});
            return;
        }
        if (msg.type === 'translate') {
            const [pyBytes, toolsTar] = await Promise.all([
                fetchGunzip(msg.baseUrl + '/build/python.wasm.gz'),
                fetchGunzip(msg.baseUrl + '/build/tools.tar.gz'),
            ]);
            const filesMap = Object.assign(untar(toolsTar), msg.modules);
            const pyMod = await WebAssembly.compile(pyBytes);
            const out = await GradiusTranslator.translateElf(new Uint8Array(), filesMap, pyMod, line => {
                if (line.startsWith('@darkmessiah ')) {
                    self.postMessage({type:'progress', detail:JSON.parse(line.slice(13))});
                }
            });
            self.postMessage({ id: msg.id, ok: true, out });
            return;
        }

        if (msg.type === 'compile') {
            await ensureCompiler(msg);
            const stderr = [];
            const api = makeApi({ memfs: cachedMemfsMod, clang: cachedClangMod }, stderr);
            await api.ready;
            populateFiles(api.memfs, cachedHeaders);
            if (msg.extraFiles) populateFiles(api.memfs, msg.extraFiles);

            const args = [
                '-cc1', '-triple', 'x86_64-unknown-freebsd12',
                '-target-cpu', 'btver2',
                '-ferror-limit', '6', '-emit-obj', '-O2', '-relaxed-aliasing', '-DSC2_PS4_NONVOLATILE_MEM',
                '-mrelocation-model', 'pic', '-pic-level', '2',
                '-std=gnu99', '-w',
                '-D__PS4__', '-D__ORBIS__', '-D_BSD_SOURCE',
                '-Iinc0', '-Igen', '-Iinc2', '-Iinc1',
                '-x', 'c', 'gen/' + msg.unit, '-o', 'out.o',
            ];
            const clang = await api.getModule('clang');
            try {
                await api.run(clang, 'clang', ...args);
            } catch (e) {
                throw new Error('Compile failed for ' + msg.unit + ': ' + (stderr.join('').slice(-600) || String(e)));
            }
            const obj = new Uint8Array(api.memfs.getFileContents('out.o'));
            const sha = sha256Hex(obj);
            self.postMessage({ id: msg.id, ok: true, objName: msg.objName, bytes: obj, sha }, [obj.buffer]);
            return;
        }

        if (msg.type === 'link') {
            if (msg.memfsMod) cachedMemfsMod = msg.memfsMod;
            if (!cachedMemfsMod) cachedMemfsMod = await WebAssembly.compile(await fetchGunzip(msg.baseUrl + '/build/memfs.gz'));
            const [lldBytes, linkTar, fselfBytes, pipeBytes] = await Promise.all([
                fetchGunzip(msg.baseUrl + '/build/lld.gz'),
                fetchGunzip(msg.baseUrl + '/build/link.tar.gz'),
                fetchGunzip(msg.baseUrl + '/build/create-fself.wasm.gz'),
                fetchGunzip(msg.baseUrl + '/build/pipeline.json.gz'),
            ]);
            const pipe = JSON.parse(new TextDecoder().decode(pipeBytes));
            const linkFiles = untar(linkTar);
            const lldMod = await WebAssembly.compile(lldBytes);
            const stderr = [];
            const api = makeApi({ memfs: cachedMemfsMod, lld: lldMod }, stderr);
            await api.ready;
            for (const [k, v] of Object.entries(linkFiles)) api.memfs.addFile(k, v);
            for (const [k, v] of Object.entries(msg.objects)) api.memfs.addFile(k, v);

            const lld = await api.getModule('lld');
            try {
                await api.run(lld, 'wasm-ld', '-flavor', 'gnu', ...pipe.args, '-o', 'dark-messiah.elf');
            } catch (e) {
                throw new Error('Link failed: ' + (stderr.join('').slice(-600) || String(e)));
            }
            const elf = new Uint8Array(api.memfs.getFileContents('dark-messiah.elf'));
            const fselfMod = await WebAssembly.compile(fselfBytes);
            const sdkLibs = pipe.sdk_libs.map(name => [name, linkFiles[name]]);
            const eboot = await GradiusFself.convertElf(elf, sdkLibs, fselfMod);
            const sha = sha256Hex(eboot);
            self.postMessage({ id: msg.id, ok: true, eboot, sha }, [eboot.buffer]);
            return;
        }
    } catch (err) {
        self.postMessage({ id: msg.id, ok: false, error: err && err.message ? err.message : String(err) });
    }
};
