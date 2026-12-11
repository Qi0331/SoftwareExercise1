const $=id=>document.getElementById(id);
let token='',page='home',snapshot={},busy=false;
function node(tag,text){const e=document.createElement(tag);e.textContent=text;return e;}
let detailId=null;
function bookCover(row){
  const wrap=node('div','');wrap.className='jacket';wrap.setAttribute('aria-hidden','true');
  wrap.append(node('strong',row[2]),node('small',row[3]));
  const url=snapshot.media?.[row[0]]?.cover;
  if(url){const img=new Image();img.alt='';img.loading='lazy';img.onerror=()=>img.remove();img.src=url;wrap.append(img);}
  return wrap;
}
function bookTile(row,featured=false){
  const tile=node('button','');tile.className=featured?'heroTile':'shelfTile';
  tile.append(bookCover(row),node('strong',row[2]),node('small',row[3]));
  if(featured)tile.append(node('span','可借 '+row[5]+' / '+row[4]+' 册'));
  tile.onclick=()=>{detailId=row[0];render();window.scrollTo(0,0);};
  return tile;
}
function detailPage(row){
  const list=$('list'),back=node('button','‹ 返回'+(page==='home'?'发现':'馆藏'));back.className='back';
  back.onclick=()=>{detailId=null;render();};list.append(back);
  const card=node('article','');card.className='detail';
  card.append(bookCover(row),node('h2',row[2]),node('p',row[3]),node('p','ISBN '+row[1]+' · 可借 '+row[5]+' / '+row[4]+' 册'));
  for(const [label,op] of (row[5]?[['借阅','borrow']]:[['领取已保留册','borrow'],['预约','reserve']])){
    const b=node('button',label);b.onclick=()=>run(async()=>{await api(op,{id:row[0]});await refresh();$('message').textContent=label+'成功';});card.append(b);
  }
  list.append(card,node('h2','内容简介'),node('p',snapshot.media?.[row[0]]?.intro||'这本书尚未录入简介。'));
}
async function api(op,fields={}){
  const res=await fetch('/api',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({op,token,...fields})});
  const value=await res.json();
  if(value.error)throw Error(value.error);
  return value;
}
async function run(task){
  if(busy)return;
  busy=true;
  try{await task();}catch(e){$('message').textContent=e.message;}finally{busy=false;}
}
async function refresh(){const next=await api('view');if(JSON.stringify(next)!==JSON.stringify(snapshot)){snapshot=next;render();}}
function homePage(){
  const list=$('list');
  const books=[...(snapshot.books||[])].sort((a,b)=>Number(b[5]>0)-Number(a[5]>0)||b[0]-a[0]);
  list.append(node('h2','本馆推荐'));
  if(books.length)list.append(bookTile(books.shift(),true));
  else list.append(node('p','暂无馆藏'));
  function shelf(title,rows){
    if(!rows.length)return;
    list.append(node('h2',title));
    const strip=node('div','');strip.className='shelf';
    rows.forEach(r=>strip.append(bookTile(r)));list.append(strip);
  }
  shelf('经典选读',(snapshot.books||[]).filter(r=>snapshot.media?.[r[0]]?.classic));
  shelf('更多馆藏',books.slice(0,8));
}
function render(){
  $('list').replaceChildren();
  $('search').hidden=page!=='books';
  document.querySelectorAll('[data-page]').forEach(b=>b.setAttribute('aria-current',String(b.dataset.page===page)));
  if(detailId!==null){const row=snapshot.books?.find(r=>r[0]===detailId);if(row){$('search').hidden=true;detailPage(row);return;}detailId=null;}
  if(page==='home'){homePage();return;}
  for(const row of snapshot[page]||[]){
    const [id,,title]=row;
    if(page==='books'&&!row.slice(1,4).join(' ').toLowerCase().includes($('search').value.trim().toLowerCase()))continue;
    const card=node('article','');
    if(page==='books'){$('list').append(bookTile(row));continue;}
    card.append(node('h3',title));
    function action(label,op,target=id){
      const b=node('button',label);
      b.onclick=()=>run(async()=>{await api(op,{id:target});await refresh();$('message').textContent=label+'成功';});
      card.append(b);
    }
    if(page==='books'){
      card.append(node('p',row[3]+' · ISBN '+row[1]+' · 可借 '+row[5]+' / '+row[4]+' 册'));
      action('借阅','borrow');
      if(!row[5] && row[4])action('预约','reserve');
    }else if(page==='loans'){
      card.append(node('p',row[8]+' · 馆藏号 '+row[3]+' · 到期 '+row[5]));
      if(!row[6]){action('续借','renew');action('归还','return');}
    }else{
      card.append(node('p',row[3]?'可领取 · 馆藏号 '+row[3]+' · 保留至 '+row[4]:'正在排队'));
      if(row[3]){const b=node('button','前往馆藏领取');b.onclick=()=>{page='books';document.getElementById("search").value=title;render();};card.append(b);}
      action('取消预约','cancel');
    }
    $('list').append(card);
  }
  if(!$('list').children.length)$('list').append(node('p','暂无符合条件的记录'));
}
$('login').onsubmit=e=>{e.preventDefault();run(async()=>{
  const result=await api('login',{name:$('name').value,password:$('pass').value});
  token=result.token;await refresh();$('pass').value='';$('login').hidden=true;$('desk').hidden=false;$('message').textContent='';
});};
document.querySelectorAll('[data-page]').forEach(b=>b.onclick=()=>{page=b.dataset.page;detailId=null;render();});
$('search').oninput=render;
$('refresh').onclick=()=>run(refresh);
$('logout').onclick=()=>location.reload();
setInterval(()=>{if(token&&!document.hidden&&!$('desk').hidden)run(refresh);},8000);


