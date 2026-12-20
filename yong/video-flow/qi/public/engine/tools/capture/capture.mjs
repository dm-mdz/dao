// Explicit browser demonstration recipe. Cookies and profiles never enter the handoff.
import fs from 'node:fs/promises';
import path from 'node:path';
import {createRequire} from 'node:module';
import {createHash} from 'node:crypto';
import {pathToFileURL} from 'node:url';
export async function capture(recipe, output, {playwright, browserExecutable} = {}) {
  const url = new URL(recipe.url);
  if (!['http:', 'https:'].includes(url.protocol) || url.username || url.password) throw Error('HTTP_URL_REQUIRED');
  if(recipe.record!==undefined&&typeof recipe.record!=='boolean')throw Error('INVALID_CAPTURE_RECORD');
  const size = recipe.viewport ?? {width:1280,height:720};
  if (![size.width,size.height].every(n=>Number.isInteger(n)&&n>=64&&n<=3840)) throw Error('INVALID_VIEWPORT');
  if (!Array.isArray(recipe.steps) || recipe.steps.length>100) throw Error('INVALID_CAPTURE_STEPS');
  const allowed = new Set(['click','fill','wait','screenshot','scroll']);
  for(const step of recipe.steps){
    if(!allowed.has(step.action))throw Error('UNSUPPORTED_CAPTURE_ACTION');
    if(['click','fill'].includes(step.action)&&(typeof step.selector!=='string'||!step.selector))throw Error('SELECTOR_REQUIRED');
    if(step.action==='fill'&&typeof step.value!=='string')throw Error('INVALID_CAPTURE_VALUE');
    if(step.action==='wait'&&(!Number.isInteger(step.ms)||step.ms<0||step.ms>10000))throw Error('INVALID_WAIT');
    if(step.action==='scroll'&&(!Number.isFinite(step.y)||Math.abs(step.y)>20000))throw Error('INVALID_SCROLL');
  }
  const target=path.resolve(output);await fs.mkdir(target); // Existing output is an error, never overwritten.
  let browser, context, video, failure, failedStep; const files=[], actions=[];
  try {
    browser=await playwright.chromium.launch({headless:true,...(browserExecutable?{executablePath:browserExecutable}:{})});
    context=await browser.newContext({viewport:size,acceptDownloads:false,...(recipe.record?{recordVideo:{dir:target,size}}:{})});
    const page=await context.newPage(); video=page.video();await page.goto(url.href,{waitUntil:'domcontentloaded',timeout:30000});
    let index=0;
    for(const step of recipe.steps){
      failedStep={index,action:step.action};
      if(step.action==='click')await page.locator(step.selector).click({timeout:10000});
      if(step.action==='fill')await page.locator(step.selector).fill(String(step.value??''),{timeout:10000});
      if(step.action==='wait')await page.waitForTimeout(step.ms);
      if(step.action==='scroll')await page.mouse.wheel(0,step.y);
      if(step.action==='screenshot'){const file=`frame-${String(index).padStart(3,'0')}.png`;await page.screenshot({path:path.join(target,file),fullPage:false});files.push(file);}
      // Do not record entered text, query strings, authorization headers or tokens.
      actions.push({index:index++,action:step.action,status:'completed'});failedStep=undefined;
    }
  } catch(error) { failure=error; }
  finally {
    try{await context?.close();}catch(error){failure??=error;}
    try{await browser?.close();}catch(error){failure??=error;}
    if(video){try{const videoPath=await video.path();files.push(path.basename(videoPath));}catch(error){failure??=error;}}
    const manifest={schema:'browser-capture/1',origin:url.origin,viewport:size,status:failure?'failed':'captured',...(failure&&failedStep?{failedStep}:{}),actions,files:[]};
    for(const name of files){try{const bytes=await fs.readFile(path.join(target,name));manifest.files.push({path:name,bytes:bytes.length,sha256:createHash('sha256').update(bytes).digest('hex')});}catch(error){failure??=error;manifest.status='failed';}}
    await fs.writeFile(path.join(target,'capture.json'),JSON.stringify(manifest,null,2)+'\n',{flag:'wx'});
  }
  if(failure)throw Object.assign(Error(failedStep?`Browser capture failed at step ${failedStep.index} (${failedStep.action}); inspect capture.json`:'Browser capture failed; inspect capture.json'),{code:'CAPTURE_FAILED'});
  return JSON.parse(await fs.readFile(path.join(target,'capture.json'),'utf8'));
}
if(process.argv[1]&&import.meta.url===pathToFileURL(path.resolve(process.argv[1])).href){
  const [recipeFile,output,modules]=process.argv.slice(2);
  if(!recipeFile||!output||!modules)throw Error('Usage: capture.mjs recipe.json NEW_OUTPUT_DIR PLAYWRIGHT_MODULES_DIR');
  const require=createRequire(path.join(path.resolve(modules),'package.json'));
  console.log(JSON.stringify(await capture(JSON.parse(await fs.readFile(recipeFile,'utf8')),output,{playwright:require('playwright'),browserExecutable:process.env.WORKBENCH_CHROME})));
}
